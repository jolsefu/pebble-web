%{
	#include <stdio.h>
	#include <stdlib.h>
	#include <string.h>
	#include "tools.c"
	#include "mips_tools.c"

	extern int yylex(void);
	extern void yyerror(const char *s);
	extern int yylineno;
	extern void lex_set_input(const char *text);
	extern void lex_release_input(void);

	int line_count = 1;
%}

%union
{
	int num;
	char *str;
	struct {
		int type;
		int num;
		char *str;
	} val;
}

%token NEWLINE
%token PRINT
%token TYPE_INT TYPE_STRING
%token <str> IDENTIFIER STRING
%token <num> INTEGER

%left '+' '-'
%left '*' '/'

%type <val> expr arith term base

%%

program         : stmt_list
                ;

stmt_list       : stmt_list stmt
                | stmt
                ;

stmt						: stmt_body NEWLINE				{ line_count++; }
                | error NEWLINE 					{ yyerrok; line_count++; }
                | NEWLINE									{ line_count++; }
                ;

stmt_body				: decl_stmt
								| assign_stmt
								| print_stmt
								;

decl_stmt				: TYPE_INT IDENTIFIER '=' expr
								{
									if (!has_line_error(line_count))
									{
										if ($4.type != VAL_INT)
											yyerror("Type mismatch: cannot assign string to int.");
										else
											declare_var($2, VAL_INT, $4.num, NULL);
									}
								}
								| TYPE_STRING IDENTIFIER '=' expr
								{
									if (!has_line_error(line_count))
									{
										if ($4.type != VAL_STR)
											yyerror("Type mismatch: cannot assign int to string.");
										else
											declare_var($2, VAL_STR, 0, $4.str);
									}
								}
								;

assign_stmt			: IDENTIFIER '=' expr
								{
									if (!has_line_error(line_count))
										assign_var($1, $3.type, $3.num, $3.str);
								}

print_stmt      : PRINT '(' expr ')'
                {
									if (!has_line_error(line_count))
									{
										if ($3.type == VAL_INT)
											result_printf("%d\n", $3.num);
										else
											result_printf("%s\n", $3.str);
									}
                }
                ;

expr						: arith						{ $$ = $1; }
								;

arith						: arith '+' term
								{
									if ($1.type != VAL_INT || $3.type != VAL_INT)
									{
										if (!has_line_error(line_count))
											yyerror("Type error: '+' requires integers.");
										$$.type = VAL_INT; $$.num = 0; $$.str = NULL;
									}
									else
									{
										$$.type = VAL_INT; $$.num = $1.num + $3.num; $$.str = NULL;
									}
								}
								| arith '-' term
								{
									if ($1.type != VAL_INT || $3.type != VAL_INT)
									{
										if (!has_line_error(line_count))
											yyerror("Type error: '-' requires integers.");
										$$.type = VAL_INT; $$.num = 0; $$.str = NULL;
									}
									else
									{
										$$.type = VAL_INT; $$.num = $1.num - $3.num; $$.str = NULL;
									}
								}
								| term						{ $$ = $1; }
								;

term						: term '*' base
								{
									if ($1.type != VAL_INT || $3.type != VAL_INT)
									{
										if (!has_line_error(line_count))
											yyerror("Type error: '*' requires integers.");
										$$.type = VAL_INT; $$.num = 0; $$.str = NULL;
									}
									else
									{
										$$.type = VAL_INT; $$.num = $1.num * $3.num; $$.str = NULL;
									}
								}
								| term '/' base
								{
									if ($1.type != VAL_INT || $3.type != VAL_INT)
									{
										if (!has_line_error(line_count))
											yyerror("Type error: '/' requires integers.");
										$$.type = VAL_INT; $$.num = 0; $$.str = NULL;
									}
									else if ($3.num == 0)
									{
										yyerror("Divison by zero.");
										$$.type = VAL_INT; $$.num = 0; $$.str = NULL;
									}
									else
									{
										$$.type = VAL_INT; $$.num = $1.num / $3.num; $$.str = NULL;
									}
								}
								| base						{ $$ = $1; }
								;

base						: INTEGER
								{
									$$.type = VAL_INT;
									$$.num = $1;
									$$.str = NULL;
								}
								| STRING
								{
									$$.type = VAL_STR;
									$$.num = 0;
									$$.str = strip_quotes_and_special_characters($1);
								}
								| IDENTIFIER
								{
									if (!get_var($1, &$$.type, &$$.num, &$$.str))
									{
										$$.type = VAL_INT;
										$$.num = 0;
										$$.str = NULL;
									}
								}
								| '(' expr ')'		{ $$ = $2; }
								;

%%

void yyerror(const char *s)
{
	record_error(line_count);
	result_printf("LINE %d: Error (%s)\n", line_count, s);
}

/* Menu, file loading, and the compile/MIPS screens live in menu.c (it contains main). */
#include "menu.c"
