#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include <stdarg.h>

#define MAX_ERRORS 100
#define MAX_VARS 100

#define VAL_INT 0
#define VAL_STR 1

extern void yyerror(const char *s);

typedef struct {
	char *name;
	int type;
	int int_val;
	char *str_val;
} symbol;

static int error_lines[MAX_ERRORS];
static int error_count = 0;
symbol sym_table[MAX_VARS];
int sym_count = 0;

/* ---------- Captured program output (what the "compiled result" screen shows) ---------- */
static char *result_buf = NULL;
static size_t result_len = 0;
static size_t result_cap = 0;

void result_reset(void)
{
	result_len = 0;
	if (result_buf)
		result_buf[0] = '\0';
}

const char *result_text(void)
{
	return result_buf ? result_buf : "";
}

void result_printf(const char *fmt, ...)
{
	va_list args;
	int needed;

	va_start(args, fmt);
	needed = vsnprintf(NULL, 0, fmt, args);
	va_end(args);
	if (needed < 0)
		return;

	if (result_len + (size_t)needed + 1 > result_cap)
	{
		size_t new_cap = (result_len + (size_t)needed + 1) * 2;
		char *grown = (char *)realloc(result_buf, new_cap);
		if (!grown)
			return;
		result_buf = grown;
		result_cap = new_cap;
	}

	va_start(args, fmt);
	vsnprintf(result_buf + result_len, result_cap - result_len, fmt, args);
	va_end(args);
	result_len += (size_t)needed;
}

/* ---------- Resetting state between runs ---------- */
void reset_errors(void)
{
	error_count = 0;
}

void reset_symbols(void)
{
	for (int i = 0; i < sym_count; i++)
	{
		free(sym_table[i].name);
		free(sym_table[i].str_val);
	}
	sym_count = 0;
}

void record_error(int line)
{
  if (error_count < MAX_ERRORS)
    error_lines[error_count++] = line;
}

int has_line_error(int line)
{
  for (int i = 0; i < error_count; i++)
    if (error_lines[i] == line)
      return 1;

  return 0;
}

char *strip_quotes_and_special_characters(const char *s)
{
	size_t len = strlen(s);
	if (len < 2 || s[0] != '"' || s[len - 1] != '"')
		return strdup(s);

	char *res = (char *)malloc(len - 1);
	if (!res)
		return NULL;

	size_t j = 0;
	for (size_t i = 1; i < len - 1; i++)
	{
		if (s[i] == '\\' && i + 1 < len - 1)
		{
			i++;
			switch (s[i])
			{
				case 'n':  res[j++] = '\n'; break;
				case 't':  res[j++] = '\t'; break;
				case 'r':  res[j++] = '\r'; break;
				case '\\': res[j++] = '\\'; break;
				case '"':  res[j++] = '"';  break;
				default:   res[j++] = s[i]; break;
			}
		}
		else
		{
			res[j++] = s[i];
		}
	}
	res[j] = '\0';
	return res;
}

int find_symbol(const char *name)
{
	for (int i = 0; i < sym_count; i++)
		if (strcmp(sym_table[i].name, name) == 0)
			return i;
	return -1;
}

void declare_var(const char *name, int type, int num, const char *str)
{
	char msg[128];

	if (find_symbol(name) != -1)
	{
		snprintf(msg, sizeof(msg), "Variable '%s' is already declared.", name);
		yyerror(msg);
		return;
	}
	if (sym_count >= MAX_VARS)
	{
		yyerror("Symbol table is full.");
		return;
	}

	sym_table[sym_count].name = strdup(name);
	sym_table[sym_count].type = type;
	sym_table[sym_count].int_val = (type == VAL_INT) ? num : 0;
	sym_table[sym_count].str_val = (type == VAL_STR) ? strdup(str) : NULL;
	sym_count++;
}

int assign_var(const char *name, int type, int num, char *str)
{
	char msg[128];
	int id = find_symbol(name);

	if (id == -1)
	{
		snprintf(msg, sizeof(msg), "Variable '%s' is not declared.", name);
		yyerror(msg);
		return -1;
	}
	if (sym_table[id].type != type)
	{
		snprintf(msg, sizeof(msg), "Type mismatch in assignment to '%s'", name);
		yyerror(msg);
		return -1;
	}

	if (type == VAL_INT)
		sym_table[id].int_val = num;
	if (type == VAL_STR)
	{
		free(sym_table[id].str_val);
		sym_table[id].str_val = str ? strdup(str) : strdup("");
	}

	return 0;
}

int get_var(const char *name, int *out_type, int *out_num, char **out_str)
{
	char msg[128];
	int id = find_symbol(name);

	if (id == -1)
	{
		snprintf(msg, sizeof(msg), "Variable '%s' is not declared.", name);
		yyerror(msg);
		return 0;
	}

	*out_type = sym_table[id].type;
	*out_num = sym_table[id].int_val;
	*out_str = sym_table[id].str_val;
	return 1;
}
