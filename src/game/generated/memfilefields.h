#ifndef OOTGZ_MEMFILEFIELDS_H
#define OOTGZ_MEMFILEFIELDS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
  uint32_t hash;
  const char *name;
} memfilefield_t;

extern const memfilefield_t memfilefields[];
extern const int memfilefields_count;

#ifdef __cplusplus
}
#endif

#endif
