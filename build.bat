@echo off
REM Build Alpha with MinGW-w64 gcc (no CMake needed).
setlocal
set CC=gcc
if not "%1"=="" set CC=%1
%CC% -std=c11 -O2 -Wall -Wextra -o alpha.exe src\main.c src\lexer.c src\parser.c src\interp.c src\arena.c src\bytecode.c src\vm.c src\compiler_bc.c src\ir.c src\aot.c src\jit.c -lm -luser32 -lshell32
if errorlevel 1 exit /b 1
echo Built alpha.exe