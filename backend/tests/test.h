// A minimal test helper: CHECK counts and prints the place of a failure, and test_end prints one line and returns the
// exit code.
#ifndef TEST_H
#define TEST_H
#include <stdio.h>
#include <stdlib.h>
static unsigned long test_checks, test_failures;
#define CHECK(ok, ...) do { __atomic_add_fetch(&test_checks, 1, __ATOMIC_RELAXED); \
    if (!(ok) && __atomic_add_fetch(&test_failures, 1, __ATOMIC_RELAXED) <= 50) { fprintf(stderr, "%s:%d: %s ", __FILE__, __LINE__, #ok); \
        fprintf(stderr, " " __VA_ARGS__); fputc('\n', stderr); } } while (0)
static inline int test_end(const char *name) { printf("%s: %lu checks, %lu failures\n", name, test_checks, test_failures); return test_failures != 0; }
#endif
