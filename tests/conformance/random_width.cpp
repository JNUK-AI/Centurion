/** @file random_width.cpp
 * @brief Check C++23 [temp.arg.nontype] for a dependent unsigned word and signed control.
 * @verifies REQ-CPP23-13-03-L01
 * @verifies REQ-CPP23-13-03-L02
 */
template <typename Word, Word Value> struct Mask {
    Word upper() const
    {
        return Value >> 32;
    }
    Word read() const
    {
        return Value;
    }
};

int main()
{
    Mask<unsigned long, 0x9876543212345678UL> high;
    Mask<long, -4294967296L> negative;
    if (high.upper() != 0x98765432UL || high.read() != 0x9876543212345678UL) {
        return 1;
    }
    return negative.upper() == -1L ? 0 : 2;
}
