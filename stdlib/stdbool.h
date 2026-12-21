/**
 * @file stdbool.h
 * @brief Annex D C-compatibility boolean header.
 */
#pragma once

// [ISO/IEC 14882:2024 Annex D] C library boolean type header.
#ifndef __bool_true_false_are_defined
#define __bool_true_false_are_defined 1
#endif
#ifndef __cplusplus
#define bool _Bool
#define true 1
#define false 0
#endif
