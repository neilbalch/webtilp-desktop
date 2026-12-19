#include "KeyTranslate.h"

KeyTranslate::KeyTranslate(QObject *parent)
    : QObject(parent)
{
}

int KeyTranslate::translate(int primary, int second, int alpha, bool secondHeld, bool alphaActive) const
{
    if (secondHeld && second > 0) {
        return second;
    }
    if (alphaActive && alpha > 0) {
        return alpha;
    }
    return primary;
}

int KeyTranslate::pcDigit(int digit, bool secondHeld, bool alphaActive) const
{
    if (digit < 0 || digit > 9) {
        return 0;
    }
    if (secondHeld) {
        if (digit == 0) {
            return 0x3E;
        }
        return 0xF2 + digit;
    }
    if (alphaActive) {
        static const int letters[] = {0x99, 0xB2, 0xB3, 0xCC, 0xAD, 0xAE, 0xAF, 0xA8, 0xA9, 0xAA};
        return letters[digit];
    }
    return 0x8E + digit;
}

int KeyTranslate::pcBackspace(bool secondHeld) const
{
    return secondHeld ? 0x0B : 0x0A;
}
