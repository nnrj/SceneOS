#ifndef SCENE_ARITHMETIC_H
#define SCENE_ARITHMETIC_H

#define RESULT_CAP 24U

/* Evaluate the complete input. Return a NUL-terminated decimal on success. */
int calculate(const char *input, char result[RESULT_CAP]);

#endif
