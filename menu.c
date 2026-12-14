/**
 * menu.c
 * Interactive front end for the Pebble language (terminal input only).
 *
 * This file is #included at the bottom of y.y (like tools.c and mips_tools.c),
 * so it can see yyparse(), line_count, and everything from the two libraries.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#define MENU_INPUT_MAX 512

static char *source = NULL;             /* the current program text (always ends with '\n') */
static size_t source_len = 0;
static int source_lines = 0;
static int is_compiled = 0;             /* 1 when the results below match `source` */

/* ==========================================================================
 *  Small input helpers
 * ========================================================================== */

/* Reads one line without its newline. Returns 0 on end of input. */
static int read_line(char *buffer, size_t size)
{
	if (!fgets(buffer, (int)size, stdin))
		return 0;
	buffer[strcspn(buffer, "\r\n")] = '\0';
	return 1;
}

static char *trim(char *s)
{
	char *end;
	while (isspace((unsigned char)*s))
		s++;
	end = s + strlen(s);
	while (end > s && isspace((unsigned char)end[-1]))
		*--end = '\0';
	return s;
}

static void wait_for_x(void)
{
	char line[MENU_INPUT_MAX];

	printf("\nPress X to return to the main menu.\n");
	while (read_line(line, sizeof(line)))
	{
		char *t = trim(line);
		if (toupper((unsigned char)t[0]) == 'X' && t[1] == '\0')
			return;
		printf("Press X to return to the main menu.\n");
	}
}

/* ==========================================================================
 *  Program source handling
 * ========================================================================== */

/* Stores a copy of text as the current program: removes '\r', guarantees a final '\n'. */
static void set_source(const char *text, size_t length)
{
	char *copy = (char *)malloc(length + 2);
	size_t i, j = 0;
	int lines = 0;

	if (!copy)
		return;

	for (i = 0; i < length; i++)
	{
		if (text[i] != '\r')
		{
			copy[j++] = text[i];
			if (text[i] == '\n')
				lines++;
		}
	}
	if (j == 0 || copy[j - 1] != '\n')
	{
		copy[j++] = '\n';
		lines++;
	}
	copy[j] = '\0';

	free(source);
	source = copy;
	source_len = j;
	source_lines = lines;
	is_compiled = 0;
}

static void print_source_numbered(void)
{
	const char *p = source;
	int n = 1;

	while (*p)
	{
		const char *nl = strchr(p, '\n');
		size_t len = nl ? (size_t)(nl - p) : strlen(p);
		printf("  %3d | %.*s\n", n++, (int)len, p);
		p += len + (nl ? 1 : 0);
	}
}

/* ==========================================================================
 *  Compiling: parse with yacc, then convert to MIPS64
 * ========================================================================== */

static void compile_source(void)
{
	char *line;
	const char *p;
	int n = 1;

	reset_symbols();
	reset_errors();
	result_reset();
	mips_reset();
	line_count = 1;

	/* Pass 1: the Pebble parser runs the program. Output and errors go to the result buffer. */
	lex_set_input(source);
	yyparse();
	lex_release_input();

	/* Pass 2: convert each error-free line to MIPS64 (EduMIPS64 1.4.0 code and data). */
	line = (char *)malloc(source_len + 1);
	if (line)
	{
		p = source;
		while (*p)
		{
			const char *nl = strchr(p, '\n');
			size_t len = nl ? (size_t)(nl - p) : strlen(p);

			memcpy(line, p, len);
			line[len] = '\0';
			if (!has_line_error(n))
				mips_translate_line(line, n);

			n++;
			p += len + (nl ? 1 : 0);
		}
		free(line);
	}

	is_compiled = 1;
}

/* Returns 1 when there is a program and it has been compiled. */
static int ensure_compiled(void)
{
	if (!source)
	{
		printf("\nNo program yet. Choose [W] to write one.\n");
		return 0;
	}
	if (!is_compiled)
		compile_source();
	return 1;
}

/* ==========================================================================
 *  Menu actions
 * ========================================================================== */

static void show_about(void)
{
	printf("\n[ ABOUT ]\n\n");
	printf("  Pebble is a simple, beginner-friendly programming language designed for people taking their\n");
	printf("  very first steps into coding. Built around clean, line-by-line syntax without heavy boilerplate or\n");
	printf("  cluttered punctuation, Pebble lets newcomers focus on core programming fundamentals, working with variables,\n");
	printf("  integers, strings, basic math, and printing output. Paired with clear, line-numbered error messages,\n");
	printf("  it makes learning how code runs approachable and straightforward from day one.\n");
	printf("\n[ END OF ABOUT ]\n");
	wait_for_x();
}

static void show_tutorial(void)
{
	printf("\n[ TUTORIAL ]\n\n");
	printf("  A Pebble program is plain text with one statement per line.\n\n");
	printf("  Variables    int age = 20           (whole numbers)\n");
	printf("               string name = \"Ana\"    (text in double quotes)\n");
	printf("  Assigning    age = age + 1          (the value must match the variable's type)\n");
	printf("  Printing     print(age)  print(name)  print(2 + 3 * 4)\n");
	printf("  Math         + - * /  and ( )       (integers only; write 0 - 5 for a negative)\n\n");
	printf("  Variables must be declared before they are used, and each one only once.\n");
	printf("  Mistakes are reported by line number on the compiled result screen.\n\n");
	printf("  Example\n\n");
	printf("      int b = 10\n");
	printf("      int c = 2 + 3\n");
	printf("      int x = (13 + 4) * 12\n");
	printf("      b = c\n");
	printf("      print(x)\n\n");
	printf("  How to run a program\n");
	printf("      [W] Type the program directly into this window, then run it with [C].\n\n");
	printf("  The MIPS64 screens [M] and [B] convert every declaration, assignment, and print\n");
	printf("  statement. The code is written for EduMIPS64 1.4.0, so you can paste it there.\n");
	printf("  Printing a value is done with LD.\n");
	printf("\n[ END OF TUTORIAL ]\n");
	wait_for_x();
}

static void write_program(void)
{
	char line[MENU_INPUT_MAX];
	char *text = NULL;
	size_t length = 0;
	int n = 0;

	printf("\nType your Pebble program, one statement per line.\n");
	printf("Type END on its own line when you are done.\n\n");

	for (;;)
	{
		char *t, *grown;
		size_t len;

		printf("  %3d | ", n + 1);
		fflush(stdout);
		if (!read_line(line, sizeof(line)))
			break;

		t = trim(line);
		if (strcmp(t, "END") == 0)
			break;

		len = strlen(line);
		grown = (char *)realloc(text, length + len + 2);
		if (!grown)
		{
			free(text);
			printf("\nNot enough memory.\n");
			return;
		}
		text = grown;
		memcpy(text + length, line, len);
		length += len;
		text[length++] = '\n';
		n++;
	}

	if (n == 0)
	{
		free(text);
		printf("\nNothing was typed, so the current program was not changed.\n");
		return;
	}

	set_source(text, length);
	free(text);
	printf("\nProgram saved (%d line%s). Choose [C] to run it.\n", n, n == 1 ? "" : "s");
}

static void show_compiled(void)
{
	const char *out;

	if (!ensure_compiled())
		return;

	printf("\n[ PEBBLE CODE ]\n\n");
	print_source_numbered();

	printf("\n[ COMPILED RESULT ]\n\n");
	out = result_text();
	if (*out)
		printf("%s", out);
	else
		printf("(The program printed nothing.)\n");
	printf("\n[ END OF COMPILED RESULT ]\n");
	wait_for_x();
}

static void print_mips_footer(void)
{
	if (mips_instr_count() == 0 && mips_data_count() == 0)
		printf("  (Nothing to convert.)\n");
	if (mips_notes()[0])
		printf("\n%s", mips_notes());
	if (error_count > 0)
		printf("\n  Note: lines with errors are not converted. See [C] for the error list.\n");
}

static void show_mips(void)
{
	char text[96];
	char data[MIPS_MAX_TEXT * 2 + 96];
	int i;

	if (!ensure_compiled())
		return;

	printf("\n[ MIPS64 INSTRUCTIONS ]\n\n");

	if (mips_data_count() > 0)
	{
		printf("  .data\n");
		for (i = 0; i < mips_data_count(); i++)
		{
			mips_data_text(i, data, sizeof(data));
			printf("      %s\n", data);
		}
		printf("\n");
	}

	if (mips_instr_count() > 0)
	{
		printf("  .code\n");
		for (i = 0; i < mips_instr_count(); i++)
		{
			mips_instr_text(i, text, sizeof(text));
			printf("      %s\n", text);
		}
	}

	print_mips_footer();
	printf("\n[ END OF MIPS64 INSTRUCTIONS ]\n");
	wait_for_x();
}

static void show_binary_hex(void)
{
	char text[96];
	char bits[33];
	int i;

	if (!ensure_compiled())
		return;

	printf("\n[ MIPS64 INSTRUCTIONS: BINARY | HEXADECIMAL | ASSEMBLY ]\n\n");

	for (i = 0; i < mips_instr_count(); i++)
	{
		uint32_t word = mips_instr_word(i);
		mips_word_to_binary(word, bits);
		mips_instr_text(i, text, sizeof(text));
		printf("  %s | %08X | %s\n", bits, (unsigned)word, text);
	}

	print_mips_footer();
	printf("\n[ END OF MIPS64 INSTRUCTIONS ]\n");
	wait_for_x();
}

/* ==========================================================================
 *  Main menu
 * ========================================================================== */

static void print_menu(void)
{
	printf("\n");
	printf("[ THE PEBBLE LANGUAGE ]\n\n");
	printf("");
	printf("Write a Pebble program, run it, and see the MIPS64 code it turns into.\n");
	printf("New here? Start with the tutorial.\n\n");
	printf("  [A] About the Language.\n");
	printf("  [T] Learn using a tutorial.\n");
	printf("  [W] Write a program here, then run it.\n");
	printf("  [C] Show the compiled result.\n");
	printf("  [M] Show the MIPS64 instructions of the current program.\n");
	printf("  [B] Show binary and hexadecimal conversions of the MIPS64 instructions.\n");
	printf("  [E] Exit program.\n\n");
	if (source)
		printf("Current program: %d line%s\n", source_lines, source_lines == 1 ? "" : "s");
	else
		printf("Current program: (none)\n");
}

static char read_choice(void)
{
	char line[MENU_INPUT_MAX];
	char *t;

	printf("\nChoose an option: ");
	fflush(stdout);
	if (!read_line(line, sizeof(line)))
		return 'E';

	t = trim(line);
	return (char)toupper((unsigned char)t[0]);
}

int main(void)
{
	for (;;)
	{
		print_menu();

		switch (read_choice())
		{
			case 'A': show_about(); break;
			case 'T': show_tutorial(); break;
			case 'W': write_program(); break;
			case 'C': show_compiled(); break;
			case 'M': show_mips(); break;
			case 'B': show_binary_hex(); break;
			case 'E': printf("\nGoodbye! :(\n"); return 0;
			default:  printf("\nThat is not an option. Please choose T, W, C, M, B, or E.\n"); break;
		}
	}
}
