#pragma once

#include <QObject>

// Cooked TI-84 Plus CE GetKey codes. 2nd and ALPHA stay local: the next
// key sends that key's 2nd or alpha result. The CE remote-key packet
// does not press the physical modifier keys.
class KeyTranslate : public QObject
{
    Q_OBJECT

public:
    explicit KeyTranslate(QObject *parent = nullptr);

    Q_INVOKABLE int translate(int primary, int second, int alpha, bool secondHeld, bool alphaActive) const;
    Q_INVOKABLE int pcDigit(int digit, bool secondHeld, bool alphaActive) const;
    Q_INVOKABLE int pcBackspace(bool secondHeld) const;
};
