#ifndef SEED_QUESTIONS_H
#define SEED_QUESTIONS_H

#include <sqlite3.h>

/* Seed 50 questions into an empty bank or upgrade the exact 20-question sample.
 * Preserve existing rows/IDs and leave custom banks untouched. */
int seed_questions(sqlite3 *db);

#endif
