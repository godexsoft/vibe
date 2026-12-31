#pragma once

#include "owner.hpp"

/**
 * @brief Adds.
 * @param wrong Nothing
 */
int
add(int left);

int
undocumented(int value);

/**
 * @brief Member of a record that another file declares.
 * @tparam T Known from the record
 * @tparam U Not known
 */
template <class T>
void
Owner<T>::apply()
{
}

/**
 * @fn elsewhere(int)
 * @brief Documents a function of another file.
 * @param missing written elsewhere
 */

/**
 * @brief Documented in both files; the first file by name wins.
 */
void
shared();
