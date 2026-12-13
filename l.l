%{
	extern void yyerror(const char *s);

	#include <stdio.h>
	#include <stdlib.h>
	#include <string.h>
	#include "y.tab.h"
%}

%option yylineno

%%

\r?\n 		            	{ return NEWLINE; }
[ \t]+                  ;

"int"                   { return TYPE_INT; }
"string"                { return TYPE_STRING; }
"print"                 { return PRINT; }

\"(\\.|[^\"\\\n])*\"    { yylval.str = strdup(yytext);  return STRING; }
[0-9]+                  { yylval.num = atoi(yytext);    return INTEGER; }
[a-zA-Z_][a-zA-Z0-9_]* 	{ yylval.str = strdup(yytext);  return IDENTIFIER; }

[-+*/=()]               { return yytext[0]; }

.                       { yyerror("Invalid Character"); }

%%

int yywrap(void) { return 1; }

/* Lets the menu feed program text (typed or loaded from a file) to the scanner. */
static YY_BUFFER_STATE scan_buffer = NULL;

void lex_set_input(const char *text)
{
	if (scan_buffer)
		yy_delete_buffer(scan_buffer);
	scan_buffer = yy_scan_string(text);
	yylineno = 1;
}

void lex_release_input(void)
{
	if (scan_buffer)
	{
		yy_delete_buffer(scan_buffer);
		scan_buffer = NULL;
	}
}
