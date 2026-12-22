#pragma once
#include <cstdio>
#include <cstdlib>
extern int g_failed, g_checks;
#define CHECK(c) do { g_checks++; if (!(c)) { g_failed++; printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)
#define CHECK_NEAR(a, b, t) do { g_checks++; double x_ = (a), y_ = (b); if (x_ - y_ > (t) || y_ - x_ > (t)) { g_failed++; printf("FAIL %s:%d  %s = %g, expected %g\n", __FILE__, __LINE__, #a, x_, y_); } } while (0)
