#pragma once

/**
 * @brief Owns.
 * @tparam T The type
 */
template <class T>
struct Owner {
    /**
     * @brief Applies.
     */
    void
    apply();
};

int
elsewhere(int value);

int
quiet();

/**
 * @brief Documented here too.
 */
void
shared();
