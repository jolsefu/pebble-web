/**
 * mips_tools.c
 * Pebble -> MIPS64 translator library.
 *
 * Adapted from MP #5 (JULES LEO M. RESERVA, CSC 112 - CSDT1). Like tools.c,
 * this file has no main() and is meant to be #included by another file.
 *
 * What it converts:
 *   int x = <arithmetic>        (declaration)
 *   x = <arithmetic>            (assignment to an int variable)
 *   print(x)                    -> lb rN, x(r0)           (as in MP #5)
 *   print(<arithmetic>)         -> the expression's code, result left in a register
 * What it skips on purpose:
 *   string declarations/assignments, print("text"), print(string_variable).
 *
 * Typical use:
 *   mips_reset();
 *   for each source line n:   mips_translate_line(line, n);
 *   for (i = 0; i < mips_instr_count(); i++) {
 *       mips_instr_text(i, buf, sizeof(buf));     // "daddiu r1, r0, #10"
 *       word = mips_instr_word(i);                // 0x2401000A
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
#define MIPS_MAX_INSTR  2048
#define MIPS_NUM_REG    26      /* registers r1..r25 are used; r0 is always zero */
#define MIPS_NOTES_SIZE 2048

/* ==========================================================================
 *  Instruction encodings
 * ==========================================================================
 * By default the opcode/funct values match the sample output
 * (e.g. daddiu r1,r0,#10 -> 2401000A, sd r1,b(r0) -> F8010008).
 * Compile with -DMIPS_OFFICIAL_ENCODING to use the official MIPS64 values
 * instead (e.g. daddiu r1,r0,#10 -> 6401000A, sd -> FC01xxxx).
 */
// #ifdef MIPS_OFFICIAL_ENCODING
#define MIPS_OPC_DADDIU 0x19
#define MIPS_OPC_LD     0x37
#define MIPS_OPC_SD     0x3F
#define MIPS_FN_DADDU   0x2D
#define MIPS_FN_DSUBU   0x2F
#define MIPS_FN_DMULT   0x1C
#define MIPS_FN_DDIV    0x1E
// #else
//   #define MIPS_OPC_DADDIU 0x09
//   #define MIPS_OPC_LD     0x3D
//   #define MIPS_OPC_SD     0x3E
//   #define MIPS_FN_DADDU   0x21
//   #define MIPS_FN_DSUBU   0x23
//   #define MIPS_FN_DMULT   0x18
//   #define MIPS_FN_DDIV    0x1A
// #endif
#define MIPS_OPC_LB     0x20
#define MIPS_OPC_LUI    0x0F
#define MIPS_OPC_ORI    0x0D
#define MIPS_FN_MFLO    0x12

enum { OP_DADDIU, OP_LUI, OP_ORI, OP_DADDU, OP_DSUBU, OP_DMULT, OP_DDIV, OP_MFLO, OP_LD, OP_SD, OP_LB };

/*
 * Operand meaning per instruction (a, b, c are register numbers):
 *   DADDIU : a = dest,  b = source,  imm
 *   LUI    : a = dest,  imm
 *   ORI    : a = dest,  b = source,  imm
 *   DADDU / DSUBU : a = dest,  b = left,  c = right
 *   DMULT / DDIV  : b = left,  c = right        (result goes to LO)
 *   MFLO   : a = dest
 *   LD / SD / LB: a = register,  var = index in the data section
 */
typedef struct {
	int op;
	int a, b, c;
	int imm;
	int var;
} mips_instr;

/* ---------- Library state ---------- */
static char mips_syms[MIPS_MAX_SYM][MIPS_MAX_NAME];   /* int variables, in declaration order */
static int mips_sym_count = 0;
static mips_instr mips_code[MIPS_MAX_INSTR];
static int mips_code_count = 0;
static char mips_notes_buf[MIPS_NOTES_SIZE];

/* ---------- Parser state (one line at a time) ---------- */
static const char *mp;              /* parse pointer */
static int mp_ok;                   /* 0 once the line cannot be converted */
static const char *mp_reason;       /* set only for resource limits worth telling the user about */
static int mp_used[MIPS_NUM_REG];   /* which registers are currently holding a value */

/* ==========================================================================
 *  Public helpers
 * ========================================================================== */

void mips_reset(void)
{
	mips_sym_count = 0;
	mips_code_count = 0;
	mips_notes_buf[0] = '\0';
}

int mips_symbol_count(void) { return mips_sym_count; }
const char *mips_symbol_name(int i) { return mips_syms[i]; }
int mips_instr_count(void) { return mips_code_count; }
const char *mips_notes(void) { return mips_notes_buf; }

static int mips_find_symbol(const char *name)
{
	int i;
	for (i = 0; i < mips_sym_count; i++)
		if (strcmp(mips_syms[i], name) == 0)
			return i;
	return -1;
}

static int mips_is_keyword(const char *name)
{
	return strcmp(name, "int") == 0 || strcmp(name, "string") == 0 || strcmp(name, "print") == 0;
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

static void mips_emit(int op, int a, int b, int c, int imm, int var)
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
	in->var = var;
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

static void mips_load_constant(int reg, long value)
{
	if (value <= 32767)
	{
		mips_emit(OP_DADDIU, reg, 0, 0, (int)value, -1);
	}
	else
	{
		/* Too big for a 16-bit immediate: build it with lui + ori */
		mips_emit(OP_LUI, reg, 0, 0, (int)((value >> 16) & 0xFFFF), -1);
		if (value & 0xFFFF)
			mips_emit(OP_ORI, reg, reg, 0, (int)(value & 0xFFFF), -1);
	}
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
		if (id < 0 || mips_is_keyword(name))   /* unknown, or a string variable */
		{
			mp_ok = 0;
			return 0;
		}

		reg = mips_alloc_reg();
		mips_emit(OP_LD, reg, 0, 0, 0, id);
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

	mips_emit(op == '*' ? OP_DMULT : OP_DDIV, 0, left, right, 0, -1);
	mips_emit(OP_MFLO, dest, 0, 0, 0, -1);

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

/*
 * Translates one source line.
 *   returns  1  the line produced MIPS code
 *            0  the line was skipped (string, text print, blank, or not arithmetic)
 *           -1  the line is arithmetic but could not be converted (see mips_notes())
 * Call this only for lines the Pebble parser accepted without errors.
 */
int mips_translate_line(const char *line, int line_no)
{
	char name[MIPS_MAX_NAME];
	char note[160];
	int is_decl = 0;
	int var, reg;
	int start = mips_code_count;
	size_t used;

	mp = line;
	mp_ok = 1;
	mp_reason = NULL;
	memset(mp_used, 0, sizeof(mp_used));

	mips_skip_ws();
	if (!mips_read_identifier(name))
		return 0;

	if (strcmp(name, "string") == 0)
		return 0;                       /* strings are not converted */

	if (strcmp(name, "print") == 0)
	{
		const char *save;
		char arg[MIPS_MAX_NAME];
		int lone = 0;

		mips_skip_ws();
		if (*mp != '(')
			return 0;
		mp++;
		mips_skip_ws();
		save = mp;

		/* print(x): just load the variable, like MP #5 does */
		if (mips_read_identifier(arg))
		{
			mips_skip_ws();
			if (*mp == ')')
				lone = 1;
		}

		if (lone)
		{
			var = mips_find_symbol(arg);
			if (var < 0 || mips_is_keyword(arg))   /* unknown, or a string variable */
				return 0;
			reg = mips_alloc_reg();
			mips_emit(OP_LB, reg, 0, 0, 0, var);
		}
		else
		{
			/* print(<arithmetic>): compute it; the result stays in a register */
			mp = save;
			mp_ok = 1;
			reg = mips_expression();
		}

		mips_skip_ws();
		if (mp_ok && *mp != ')')
			mp_ok = 0;
		else if (mp_ok)
			mp++;
		mips_skip_ws();
		if (mp_ok && *mp != '\0')
			mp_ok = 0;

		goto finish;
	}

	if (strcmp(name, "int") == 0)
	{
		is_decl = 1;
		if (!mips_read_identifier(name) || mips_is_keyword(name))
			return 0;
		if (mips_find_symbol(name) >= 0)
			return 0;
		if (mips_sym_count >= MIPS_MAX_SYM)
		{
			snprintf(note, sizeof(note), "Line %d: not converted (too many variables)\n", line_no);
			goto add_note;
		}
		var = mips_sym_count;           /* index this variable will get */
	}
	else
	{
		var = mips_find_symbol(name);
		if (var < 0)                    /* not an int variable (maybe a string) */
			return 0;
	}

	mips_skip_ws();
	if (*mp != '=')
		return 0;
	mp++;

	reg = mips_expression();
	mips_skip_ws();
	if (mp_ok && *mp != '\0')
		mp_ok = 0;                      /* leftover characters */

	mips_emit(OP_SD, reg, 0, 0, 0, var);

finish:
	if (!mp_ok)
	{
		mips_code_count = start;        /* throw away the half-built line */
		if (!mp_reason)
			return 0;
		snprintf(note, sizeof(note), "Line %d: not converted (%s)\n", line_no, mp_reason);
		goto add_note;
	}

	if (is_decl)
		strcpy(mips_syms[mips_sym_count++], name);
	return 1;

add_note:
	used = strlen(mips_notes_buf);
	if (used + strlen(note) < sizeof(mips_notes_buf))
		strcat(mips_notes_buf, note);
	return -1;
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
		case OP_LUI:    snprintf(out, size, "lui r%d, #%d", in->a, in->imm); break;
		case OP_ORI:    snprintf(out, size, "ori r%d, r%d, #%d", in->a, in->b, in->imm); break;
		case OP_DADDU:  snprintf(out, size, "daddu r%d, r%d, r%d", in->a, in->b, in->c); break;
		case OP_DSUBU:  snprintf(out, size, "dsubu r%d, r%d, r%d", in->a, in->b, in->c); break;
		case OP_DMULT:  snprintf(out, size, "dmult r%d, r%d", in->b, in->c); break;
		case OP_DDIV:   snprintf(out, size, "ddiv r%d, r%d", in->b, in->c); break;
		case OP_MFLO:   snprintf(out, size, "mflo r%d", in->a); break;
		case OP_LD:     snprintf(out, size, "ld r%d, %s(r0)", in->a, mips_syms[in->var]); break;
		case OP_SD:     snprintf(out, size, "sd r%d, %s(r0)", in->a, mips_syms[in->var]); break;
		case OP_LB:     snprintf(out, size, "lb r%d, %s(r0)", in->a, mips_syms[in->var]); break;
		default:        snprintf(out, size, "?"); break;
	}
}

static uint32_t mips_r_type(int rs, int rt, int rd, int funct)
{
	return ((uint32_t)rs << 21) | ((uint32_t)rt << 16) | ((uint32_t)rd << 11) | (uint32_t)funct;
}

static uint32_t mips_i_type(int opcode, int rs, int rt, int imm)
{
	return ((uint32_t)opcode << 26) | ((uint32_t)rs << 21) | ((uint32_t)rt << 16) | ((uint32_t)imm & 0xFFFF);
}

/* The 32-bit machine word for instruction i. Variables live at offset (index * 8) from r0. */
uint32_t mips_instr_word(int i)
{
	const mips_instr *in = &mips_code[i];

	switch (in->op)
	{
		case OP_DADDIU: return mips_i_type(MIPS_OPC_DADDIU, in->b, in->a, in->imm);
		case OP_LUI:    return mips_i_type(MIPS_OPC_LUI, 0, in->a, in->imm);
		case OP_ORI:    return mips_i_type(MIPS_OPC_ORI, in->b, in->a, in->imm);
		case OP_DADDU:  return mips_r_type(in->b, in->c, in->a, MIPS_FN_DADDU);
		case OP_DSUBU:  return mips_r_type(in->b, in->c, in->a, MIPS_FN_DSUBU);
		case OP_DMULT:  return mips_r_type(in->b, in->c, 0, MIPS_FN_DMULT);
		case OP_DDIV:   return mips_r_type(in->b, in->c, 0, MIPS_FN_DDIV);
		case OP_MFLO:   return mips_r_type(0, 0, in->a, MIPS_FN_MFLO);
		case OP_LD:     return mips_i_type(MIPS_OPC_LD, 0, in->a, in->var * 8);
		case OP_SD:     return mips_i_type(MIPS_OPC_SD, 0, in->a, in->var * 8);
		case OP_LB:     return mips_i_type(MIPS_OPC_LB, 0, in->a, in->var * 8);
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
