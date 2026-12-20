// This translation unit is scanned for documentation but is not part of the
// executable target. It demonstrates C++20 module syntax in the site.
export module sample.showcase;

/** @brief Declarations exported from a small sample module. */
export namespace sample::modular {

/** @brief Return a value from the module.
 * @param value Input value.
 * @return The same value.
 */
int
identity(int value)
{
    return value;
}

}  // namespace sample::modular
