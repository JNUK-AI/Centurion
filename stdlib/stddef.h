/**
 * @file stddef.h
 * @brief Annex D C-compatibility forwarding header for cstddef.
 */
#pragma once

#include <cstddef>

// [ISO/IEC 14882:2024 §D.10] Standard definitions compatibility header.

using nullptr_t = std::nullptr_t;
