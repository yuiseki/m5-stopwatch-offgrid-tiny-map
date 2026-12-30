#pragma once
#include <stdio.h>
static int checks = 0, fails = 0;
#define OK(cond) do { checks++; if (!(cond)) { fails++; printf("  NG %s:%d %s\n", __FILE__, __LINE__, #cond); } } while (0)
#define DONE() (printf("%s  %d checks, %d failures\n", fails ? "FAIL" : "PASS", checks, fails), fails ? 1 : 0)
