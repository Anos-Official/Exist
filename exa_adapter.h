#ifndef EXA_ADAPTER_H
#define EXA_ADAPTER_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Trusted host registers callbacks. 0 = success; other values = error.
 * output_size is input capacity and output length. No ownership transfers. */
typedef int (*exa_buffer_adapter)(const uint8_t* input, size_t input_size,
                                  uint8_t* output, size_t* output_size);
#ifdef __cplusplus
}
#endif
#endif
