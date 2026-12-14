/**
 * mips_tools.c
 * Pebble -> MIPS64 translator library, written for EduMIPS64 1.4.0.
 *
 * Adapted from MP #5 (JULES LEO M. RESERVA, CSC 112 - CSDT1). Like tools.c,
 * this file has no main() and is meant to be #included by another file.
 *
 * The ONLY instructions it ever produces are:
 *     DADDIU  DADDU  DSUBU  DMUL  DDIV  LD  SD
 *
 * What it converts:
 *   int x = <arithmetic>        -> x: .word64 0        + code that computes the value and SDs it
 *   x = <arithmetic>            -> code that computes the value and SDs it
 *   string s = "text"           -> s: .asciiz "text"   (data only, no code)
 *   s = "other"                 -> a new .asciiz item; later prints of s use that item
 *   print(x) / print(2 + 3)     -> LD the variable, or compute the expression into a register
 *   print(s) / print("text")    -> LD the string's .asciiz label
 *
 * Programs are straight-line (no branches), so the library always knows which
 * string a variable holds at each point. That is how reassigned strings work.
 *
 * Typical use:
 *   mips_reset();
 *   for each source line n:   mips_translate_line(line, n);
 *   for (i = 0; i < mips_data_count(); i++)  mips_data_text(i, buf, sizeof(buf));
 *   for (i = 0; i < mips_instr_count(); i++) {
 *       mips_instr_text(i, buf, sizeof(buf));      // "daddiu r1, r0, #10"
 *       word = mips_instr_word(i);                 // 0x6401000A
 *   }
 */

#ifndef MIPS_TOOLS_C
#define MIPS_TOOLS_C

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <stdint.h>

#define MIPS_MAX_SYM    128
#define MIPS_MAX_NAME   64
#define MIPS_MAX_LABEL  (MIPS_MAX_NAME + 16)
#define MIPS_MAX_ITEMS  256     /* data items (variables, reassigned strings, printed literals) */
#define MIPS_MAX_TEXT   256     /* longest string, including the terminating NUL */
#define MIPS_MAX_ADDR   32767   /* ld/sd offsets are 16-bit signed */
#define MIPS_MAX_INSTR  2048
#define MIPS_NUM_REG    26      /* registers r1..r25 are used; r0 is always zero */
#define MIPS_NOTES_SIZE 2048

/* ==========================================================================
 *  Instruction encodings (official MIPS64; DMUL and DDIV are the three-operand
 *  Release 6 forms that EduMIPS64 1.4.0 supports)
 * ========================================================================== */
#define MIPS_OPC_DADDIU 0x19
#define MIPS_OPC_LD     0x37
#define MIPS_OPC_SD     0x3F
#define MIPS_FN_DADDU   0x2D
#define MIPS_FN_DSUBU   0x2F
#define MIPS_FN_DMUL    0x1C
#define MIPS_FN_DDIV    0x1E
#define MIPS_SHAMT_R6   2       /* DMUL and DDIV use shamt = 00010 */

enum { OP_DADDIU, OP_DADDU, OP_DSUBU, OP_DMUL, OP_DDIV, OP_LD, OP_SD };

/*
 * Operand meaning per instruction (a, b, c are register numbers):
 *   DADDIU : a = dest,  b = source,  imm
 *   DADDU / DSUBU / DMUL / DDIV : a = dest,  b = left,  c = right
 *   LD / SD: a = register,  item = index of the data item (label)
 */
typedef struct {
	int op;
	int a, b, c;
	int imm;
	int item;
} mips_instr;

/* One entry of the .data section */
typedef struct {
	char label[MIPS_MAX_LABEL];
	int is_str;                 /* 1 = .asciiz, 0 = .word64 */
	char text[MIPS_MAX_TEXT];   /* decoded string contents (strings only) */
	int address;                /* byte offset from the start of .data */
} mips_item;

/* One Pebble variable the library knows about */
typedef struct {
	char name[MIPS_MAX_NAME];
	int is_str;
	int item;                   /* data item it currently lives in */
} mips_var;

/* ---------- Library state ---------- */
static mips_var mips_vars[MIPS_MAX_SYM];
static int mips_var_count = 0;
static mips_item mips_items[MIPS_MAX_ITEMS];
static int mips_item_count = 0;
static int mips_next_addr = 0;
static mips_instr mips_code[MIPS_MAX_INSTR];
static int mips_code_count = 0;
static char mips_notes_buf[MIPS_NOTES_SIZE];

/* ---------- Parser state (one line at a time) ---------- */
static const char *mp;              /* parse pointer */
static int mp_ok;                   /* 0 once the line cannot be converted */
static const char *mp_reason;       /* set only for limits worth telling the user about */
static int mp_used[MIPS_NUM_REG];   /* which registers are currently holding a value */

/* ==========================================================================
 *  Public helpers
 * ========================================================================== */

void mips_reset(void)
{
	mips_var_count = 0;
	mips_item_count = 0;
	mips_next_addr = 0;
	mips_code_count = 0;
	mips_notes_buf[0] = '\0';
}

int mips_instr_count(void) { return mips_code_count; }
int mips_data_count(void) { return mips_item_count; }
const char *mips_notes(void) { return mips_notes_buf; }

static int mips_find_symbol(const char *name)
{
	int i;
	for (i = 0; i < mips_var_count; i++)
		if (strcmp(mips_vars[i].name, name) == 0)
			return i;
	return -1;
}

static int mips_is_keyword(const char *name)
{
	return strcmp(name, "int") == 0 || strcmp(name, "string") == 0 || strcmp(name, "print") == 0;
}

/* Labels are not case-sensitive in EduMIPS64, so "x" and "X" would clash. */
static int mips_same_name(const char *a, const char *b)
{
	while (*a && *b)
	{
		if (tolower((unsigned char)*a) != tolower((unsigned char)*b))
			return 0;
		a++;
		b++;
	}
	return *a == *b;
}

static int mips_label_used(const char *label)
{
	int i;
	for (i = 0; i < mips_item_count; i++)
		if (mips_same_name(mips_items[i].label, label))
			return 1;
	for (i = 0; i < mips_var_count; i++)
		if (mips_same_name(mips_vars[i].name, label))
			return 1;
	return 0;
}

/* r0..r31 would be read as registers if used as a label */
static int mips_looks_like_register(const char *name)
{
	if ((name[0] != 'r' && name[0] != 'R') || !isdigit((unsigned char)name[1]))
		return 0;
	for (name++; *name; name++)
		if (!isdigit((unsigned char)*name))
			return 0;
	return 1;
}

/* ==========================================================================
 *  Code generation helpers
 * ========================================================================== */

static void mips_fail(const char *reason)
{
	mp_ok = 0;
	if (reason && !mp_reason)
		mp_reason = reason;
}

static void mips_emit(int op, int a, int b, int c, int imm, int item)
{
	mips_instr *in;

	if (!mp_ok)
		return;
	if (mips_code_count >= MIPS_MAX_INSTR)
	{
		mips_fail("too many instructions");
		return;
	}
	in = &mips_code[mips_code_count++];
	in->op = op;
	in->a = a;
	in->b = b;
	in->c = c;
	in->imm = imm;
	in->item = item;
}

/* Registers are handed out lowest-first and given back as soon as an operand is consumed. */
static int mips_alloc_reg(void)
{
	int r;
	for (r = 1; r < MIPS_NUM_REG; r++)
	{
		if (!mp_used[r])
		{
			mp_used[r] = 1;
			return r;
		}
	}
	mips_fail("expression needs more than 25 registers");
	return 0;
}

static void mips_free_reg(int r)
{
	if (r > 0 && r < MIPS_NUM_REG)
		mp_used[r] = 0;
}

/*
 * Loads a non-negative constant into reg using only DADDIU / DMUL / DADDU.
 * Up to 32767 fits in one DADDIU. Bigger numbers are built in base 16384:
 *      value = (d2 * 16384 + d1) * 16384 + d0
 */
static void mips_load_constant(int reg, long value)
{
	int digits[4];
	int n = 0, i, base_reg, tmp_reg;

	if (value <= 32767)
	{
		mips_emit(OP_DADDIU, reg, 0, 0, (int)value, -1);
		return;
	}

	while (value > 0)
	{
		digits[n++] = (int)(value % 16384);
		value /= 16384;
	}

	base_reg = mips_alloc_reg();
	tmp_reg = mips_alloc_reg();

	mips_emit(OP_DADDIU, reg, 0, 0, digits[n - 1], -1);
	mips_emit(OP_DADDIU, base_reg, 0, 0, 16384, -1);
	for (i = n - 2; i >= 0; i--)
	{
		mips_emit(OP_DMUL, reg, reg, base_reg, 0, -1);
		if (digits[i] != 0)
		{
			mips_emit(OP_DADDIU, tmp_reg, 0, 0, digits[i], -1);
			mips_emit(OP_DADDU, reg, reg, tmp_reg, 0, -1);
		}
	}

	mips_free_reg(base_reg);
	mips_free_reg(tmp_reg);
}

/* ==========================================================================
 *  Data section
 * ========================================================================== */

/* Picks a label for base: the name itself if free, otherwise name_2, name_3, ... */
static void mips_make_label(const char *base, char *out)
{
	int n = 2;

	snprintf(out, MIPS_MAX_LABEL, "%s", base);
	while (mips_label_used(out))
		snprintf(out, MIPS_MAX_LABEL, "%s_%d", base, n++);
}

/* Adds a .word64 (is_str = 0) or .asciiz (is_str = 1) item. Returns its index, or -1 on failure. */
static int mips_add_item(const char *base, int is_str, const char *text)
{
	mips_item *it;
	int size;

	if (mips_item_count >= MIPS_MAX_ITEMS)
	{
		mips_fail("too many data items");
		return -1;
	}
	if (mips_next_addr > MIPS_MAX_ADDR)
	{
		mips_fail("data section is too large");
		return -1;
	}

	it = &mips_items[mips_item_count];
	mips_make_label(base, it->label);
	it->is_str = is_str;
	it->address = mips_next_addr;
	snprintf(it->text, sizeof(it->text), "%s", is_str ? text : "");

	/* every directive starts on a new 64-bit doubleword */
	size = is_str ? ((int)strlen(text) + 1 + 7) / 8 * 8 : 8;
	mips_next_addr += size;
	return mips_item_count++;
}

static void mips_add_var(const char *name, int is_str, int item)
{
	snprintf(mips_vars[mips_var_count].name, MIPS_MAX_NAME, "%s", name);
	mips_vars[mips_var_count].is_str = is_str;
	mips_vars[mips_var_count].item = item;
	mips_var_count++;
}

/* Text of one .data line, e.g.  x: .word64 0   or   s: .asciiz "hi\n" */
void mips_data_text(int i, char *out, size_t size)
{
	const mips_item *it = &mips_items[i];
	const char *p;
	size_t len;

	if (!it->is_str)
	{
		snprintf(out, size, "%s: .word64 0", it->label);
		return;
	}

	snprintf(out, size, "%s: .asciiz \"", it->label);
	len = strlen(out);
	for (p = it->text; *p && len + 4 < size; p++)
	{
		switch (*p)
		{
			case '\n': out[len++] = '\\'; out[len++] = 'n'; break;
			case '\t': out[len++] = '\\'; out[len++] = 't'; break;
			case '"':  out[len++] = '\\'; out[len++] = '"'; break;
			case '\\': out[len++] = '\\'; out[len++] = '\\'; break;
			default:   out[len++] = *p; break;
		}
	}
	out[len++] = '"';
	out[len] = '\0';
}

/* ==========================================================================
 *  Tokenizing helpers
 * ========================================================================== */

static void mips_skip_ws(void)
{
	while (isspace((unsigned char)*mp))
		mp++;
}

static int mips_read_identifier(char *buffer)
{
	int length = 0;
	mips_skip_ws();

	if (!(isalpha((unsigned char)*mp) || *mp == '_'))
		return 0;

	while (isalnum((unsigned char)*mp) || *mp == '_')
	{
		if (length < MIPS_MAX_NAME - 1)
			buffer[length++] = *mp;
		else
			mp_ok = 0;
		mp++;
	}
	buffer[length] = '\0';
	return mp_ok;
}

/* Reads "..." (mp is on the opening quote) into out, decoding escapes like Pebble does. */
static int mips_read_literal(char *out)
{
	size_t j = 0;
	unsigned char c;

	mp++;
	while (*mp && *mp != '"')
	{
		c = (unsigned char)*mp;
		if (c == '\\' && mp[1] != '\0')
		{
			mp++;
			switch (*mp)
			{
				case 'n': c = '\n'; break;
				case 't': c = '\t'; break;
				case 'r': c = '\r'; break;
				default:  c = (unsigned char)*mp; break;
			}
		}
		mp++;

		/* EduMIPS64 strings can hold printable ASCII, \n and \t */
		if (c == '\n' || c == '\t' || (c >= 0x20 && c < 0x7F))
		{
			if (j >= MIPS_MAX_TEXT - 1)
			{
				mips_fail("string is longer than 255 characters");
				return 0;
			}
			out[j++] = (char)c;
		}
	}

	if (*mp != '"')
		return 0;
	mp++;
	out[j] = '\0';
	return 1;
}

/* ==========================================================================
 *  STRING EXPRESSIONS:  S -> "text" | string_variable | '(' S ')'
 *  (Pebble has no string operators, so a string value is always known here.)
 *  Returns 1 and fills out. *item is set to the variable's data item when the
 *  value came straight from a variable, or -1 when it came from a literal.
 * ========================================================================== */
static int mips_string_expr(char *out, int *item)
{
	char name[MIPS_MAX_NAME];
	int v;

	if (item)
		*item = -1;

	mips_skip_ws();

	if (*mp == '"')
		return mips_read_literal(out);

	if (*mp == '(')
	{
		mp++;
		if (!mips_string_expr(out, item))
			return 0;
		mips_skip_ws();
		if (*mp != ')')
			return 0;
		mp++;
		return 1;
	}

	if (mips_read_identifier(name))
	{
		v = mips_find_symbol(name);
		if (v < 0 || !mips_vars[v].is_str || mips_is_keyword(name))
			return 0;
		strcpy(out, mips_items[mips_vars[v].item].text);
		if (item)
			*item = mips_vars[v].item;
		return 1;
	}

	return 0;
}

/* ==========================================================================
 *  EXPRESSION COMPILER (left recursion eliminated, same scheme as MP #5)
 * ==========================================================================
 *
 *  Original (left-recursive)         Transformed (A -> A a | b  =>  A -> b A', A' -> a A' | e)
 *  E -> E '+' T | E '-' T | T        E  -> T E'      E' -> '+' T E' | '-' T E' | e
 *  T -> T '*' F | T '/' F | F        T  -> F T'      T' -> '*' F T' | '/' F T' | e
 *  F -> '(' E ')' | num | id         (no change needed)
 *
 *  Pebble has no unary minus and no '%', so neither appears here.
 *  Every function returns the register that holds the value it computed.
 * ========================================================================== */

static int mips_expression(void);

/* F -> '(' E ')' | num | id */
static int mips_factor(void)
{
	char name[MIPS_MAX_NAME];
	char *end_ptr;
	long value;
	int reg, id;

	mips_skip_ws();
	if (!mp_ok)
		return 0;

	if (*mp == '(')
	{
		mp++;
		reg = mips_expression();
		mips_skip_ws();
		if (!mp_ok)
			return 0;
		if (*mp != ')')
		{
			mp_ok = 0;
			return 0;
		}
		mp++;
		return reg;
	}

	if (isdigit((unsigned char)*mp))
	{
		value = strtol(mp, &end_ptr, 10);
		mp = end_ptr;

		if (value > 2147483647L)
		{
			mips_fail("number is larger than a 32-bit int");
			return 0;
		}

		reg = mips_alloc_reg();
		if (mp_ok)
			mips_load_constant(reg, value);
		return reg;
	}

	if (mips_read_identifier(name))
	{
		id = mips_find_symbol(name);
		if (id < 0 || mips_vars[id].is_str || mips_is_keyword(name))   /* unknown, or a string */
		{
			mp_ok = 0;
			return 0;
		}

		reg = mips_alloc_reg();
		mips_emit(OP_LD, reg, 0, 0, 0, mips_vars[id].item);
		return reg;
	}

	mp_ok = 0;
	return 0;
}

/* T' -> '*' F T' | '/' F T' | e */
static int mips_term_prime(int left)
{
	char op;
	int right, dest;

	mips_skip_ws();
	op = *mp;

	if (op != '*' && op != '/')
		return left;                    /* epsilon */

	mp++;
	right = mips_factor();
	if (!mp_ok)
		return left;

	mips_free_reg(left);
	mips_free_reg(right);
	dest = mips_alloc_reg();
	if (!mp_ok)
		return left;

	mips_emit(op == '*' ? OP_DMUL : OP_DDIV, dest, left, right, 0, -1);

	return mips_term_prime(dest);
}

/* T -> F T' */
static int mips_term(void)
{
	int left = mips_factor();
	if (!mp_ok)
		return 0;
	return mips_term_prime(left);
}

/* E' -> '+' T E' | '-' T E' | e */
static int mips_expression_prime(int left)
{
	char op;
	int right, dest;

	mips_skip_ws();
	op = *mp;

	if (op != '+' && op != '-')
		return left;                    /* epsilon */

	mp++;
	right = mips_term();
	if (!mp_ok)
		return left;

	mips_free_reg(left);
	mips_free_reg(right);
	dest = mips_alloc_reg();
	if (!mp_ok)
		return left;

	mips_emit(op == '+' ? OP_DADDU : OP_DSUBU, dest, left, right, 0, -1);

	return mips_expression_prime(dest);
}

/* E -> T E' */
static int mips_expression(void)
{
	int left = mips_term();
	if (!mp_ok)
		return 0;
	return mips_expression_prime(left);
}

/* ==========================================================================
 *  Statement translator
 * ========================================================================== */

/* Throws away everything the current line added. Returns -1 (with a note) or 0 (silently skipped). */
static int mips_abort(int start_code, int start_items, int start_addr, int line_no)
{
	char note[160];

	mips_code_count = start_code;
	mips_item_count = start_items;
	mips_next_addr = start_addr;

	if (!mp_reason)
		return 0;

	snprintf(note, sizeof(note), "Line %d: not converted (%s)\n", line_no, mp_reason);
	if (strlen(mips_notes_buf) + strlen(note) < sizeof(mips_notes_buf))
		strcat(mips_notes_buf, note);
	return -1;
}

/*
 * Translates one source line.
 *   returns  1  the line produced MIPS code and/or data
 *            0  the line was skipped (blank, or not something this library converts)
 *           -1  the line is valid Pebble but could not be converted (see mips_notes())
 * Call this only for lines the Pebble parser accepted without errors.
 */
int mips_translate_line(const char *line, int line_no)
{
	char name[MIPS_MAX_NAME];
	char text[MIPS_MAX_TEXT];
	int s_code = mips_code_count;
	int s_items = mips_item_count;
	int s_addr = mips_next_addr;
	int is_decl = 0, decl_str = 0;
	int v = -1, reg = 0, item = -1;

	mp = line;
	mp_ok = 1;
	mp_reason = NULL;
	memset(mp_used, 0, sizeof(mp_used));

	mips_skip_ws();
	if (!mips_read_identifier(name))
		return 0;

	/* ---------- print(...) ---------- */
	if (strcmp(name, "print") == 0)
	{
		const char *save;

		mips_skip_ws();
		if (*mp != '(')
			return 0;
		mp++;
		mips_skip_ws();
		save = mp;

		/* print("text") or print(string_variable): LD its .asciiz label */
		if (mips_string_expr(text, &item))
		{
			mips_skip_ws();
			if (*mp == ')')
			{
				mp++;
				mips_skip_ws();
				if (*mp != '\0')
					return 0;

				if (item < 0)                       /* a literal needs a data item of its own */
					item = mips_add_item("str", 1, text);
				reg = mips_alloc_reg();
				mips_emit(OP_LD, reg, 0, 0, 0, item);
				return mp_ok ? 1 : mips_abort(s_code, s_items, s_addr, line_no);
			}
		}
		if (!mp_ok)
			return mips_abort(s_code, s_items, s_addr, line_no);

		/* print(x) or print(arithmetic): compute it; the value ends up in a register */
		mp = save;
		mp_ok = 1;
		reg = mips_expression();
		mips_skip_ws();
		if (mp_ok && *mp == ')')
			mp++;
		else
			mp_ok = 0;
		mips_skip_ws();
		if (mp_ok && *mp != '\0')
			mp_ok = 0;

		return mp_ok ? 1 : mips_abort(s_code, s_items, s_addr, line_no);
	}

	/* ---------- int / string declaration, or assignment ---------- */
	if (strcmp(name, "int") == 0 || strcmp(name, "string") == 0)
	{
		is_decl = 1;
		decl_str = (name[0] == 's');

		if (!mips_read_identifier(name) || mips_is_keyword(name))
			return 0;
		if (mips_find_symbol(name) >= 0)
			return 0;                               /* already declared */

		if (mips_label_used(name) || mips_looks_like_register(name))
			mips_fail("this name clashes with another label or a register name");
		else if (mips_var_count >= MIPS_MAX_SYM)
			mips_fail("too many variables");
		if (!mp_ok)
			return mips_abort(s_code, s_items, s_addr, line_no);
	}
	else
	{
		v = mips_find_symbol(name);
		if (v < 0)
			return 0;
	}

	mips_skip_ws();
	if (*mp != '=')
		return 0;
	mp++;

	/* string declaration / assignment: only .asciiz data, no instructions */
	if (is_decl ? decl_str : mips_vars[v].is_str)
	{
		if (!mips_string_expr(text, NULL))
			return mp_ok ? 0 : mips_abort(s_code, s_items, s_addr, line_no);
		mips_skip_ws();
		if (*mp != '\0')
			return 0;

		item = mips_add_item(name, 1, text);
		if (!mp_ok)
			return mips_abort(s_code, s_items, s_addr, line_no);

		if (is_decl)
			mips_add_var(name, 1, item);
		else
			mips_vars[v].item = item;
		return 1;
	}

	/* int declaration / assignment: compute the value, then SD it */
	reg = mips_expression();
	mips_skip_ws();
	if (mp_ok && *mp != '\0')
		mp_ok = 0;                                  /* leftover characters */

	if (mp_ok)
		item = is_decl ? mips_add_item(name, 0, "") : mips_vars[v].item;
	mips_emit(OP_SD, reg, 0, 0, 0, item);

	if (!mp_ok)
		return mips_abort(s_code, s_items, s_addr, line_no);

	if (is_decl)
		mips_add_var(name, 0, item);
	return 1;
}

/* ==========================================================================
 *  Output: assembly text, machine word, binary string
 * ========================================================================== */

void mips_instr_text(int i, char *out, size_t size)
{
	const mips_instr *in = &mips_code[i];

	switch (in->op)
	{
		case OP_DADDIU: snprintf(out, size, "daddiu r%d, r%d, #%d", in->a, in->b, in->imm); break;
		case OP_DADDU:  snprintf(out, size, "daddu r%d, r%d, r%d", in->a, in->b, in->c); break;
		case OP_DSUBU:  snprintf(out, size, "dsubu r%d, r%d, r%d", in->a, in->b, in->c); break;
		case OP_DMUL:   snprintf(out, size, "dmul r%d, r%d, r%d", in->a, in->b, in->c); break;
		case OP_DDIV:   snprintf(out, size, "ddiv r%d, r%d, r%d", in->a, in->b, in->c); break;
		case OP_LD:     snprintf(out, size, "ld r%d, %s(r0)", in->a, mips_items[in->item].label); break;
		case OP_SD:     snprintf(out, size, "sd r%d, %s(r0)", in->a, mips_items[in->item].label); break;
		default:        snprintf(out, size, "?"); break;
	}
}

static uint32_t mips_r_type(int rs, int rt, int rd, int shamt, int funct)
{
	return ((uint32_t)rs << 21) | ((uint32_t)rt << 16) | ((uint32_t)rd << 11) |
	       ((uint32_t)shamt << 6) | (uint32_t)funct;
}

static uint32_t mips_i_type(int opcode, int rs, int rt, int imm)
{
	return ((uint32_t)opcode << 26) | ((uint32_t)rs << 21) | ((uint32_t)rt << 16) | ((uint32_t)imm & 0xFFFF);
}

/* The 32-bit machine word for instruction i. A label's offset is its address in .data. */
uint32_t mips_instr_word(int i)
{
	const mips_instr *in = &mips_code[i];

	switch (in->op)
	{
		case OP_DADDIU: return mips_i_type(MIPS_OPC_DADDIU, in->b, in->a, in->imm);
		case OP_DADDU:  return mips_r_type(in->b, in->c, in->a, 0, MIPS_FN_DADDU);
		case OP_DSUBU:  return mips_r_type(in->b, in->c, in->a, 0, MIPS_FN_DSUBU);
		case OP_DMUL:   return mips_r_type(in->b, in->c, in->a, MIPS_SHAMT_R6, MIPS_FN_DMUL);
		case OP_DDIV:   return mips_r_type(in->b, in->c, in->a, MIPS_SHAMT_R6, MIPS_FN_DDIV);
		case OP_LD:     return mips_i_type(MIPS_OPC_LD, 0, in->a, mips_items[in->item].address);
		case OP_SD:     return mips_i_type(MIPS_OPC_SD, 0, in->a, mips_items[in->item].address);
	}
	return 0;
}

/* Writes the 32 binary digits of word into out (needs 33 bytes). */
void mips_word_to_binary(uint32_t word, char *out)
{
	int bit;
	for (bit = 0; bit < 32; bit++)
		out[bit] = (word & ((uint32_t)1 << (31 - bit))) ? '1' : '0';
	out[32] = '\0';
}

#endif /* MIPS_TOOLS_C */
