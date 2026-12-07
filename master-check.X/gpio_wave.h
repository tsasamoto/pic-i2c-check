#ifndef GPIO_WAVE_H
#define GPIO_WAVE_H

#include <xc.h>
#include <stdbool.h>
#include <stdint.h>

#define WAVE_SCL 0x08U
#define WAVE_SDA 0x10U
#define WAVE_IDLE (WAVE_SCL | WAVE_SDA)
#define WaveSclLow() (TRISCbits.TRISC3 = 0)
#define WaveSclRelease() (TRISCbits.TRISC3 = 1)
#define WaveSdaLow() (TRISCbits.TRISC4 = 0)
#define WaveSdaRelease() (TRISCbits.TRISC4 = 1)

typedef enum { WAVE_OK, WAVE_NACK, WAVE_TIMEOUT } WaveResult;

static inline void WaveSetup(void)
{
    TRISC |= WAVE_IDLE;
    LATC &= (uint8_t)~WAVE_IDLE;
    ANSELC &= (uint8_t)~WAVE_IDLE;
    ODCONC |= WAVE_IDLE;
}

static inline bool WaveRaiseClock(void)
{
    WaveSclRelease();
    for (uint16_t wait = 0; wait < 2000U; ++wait)
    {
        if (PORTCbits.RC3)
        {
            return true;
        }
        __delay_us(5);
    }
    return false;
}

static inline bool WaveStart(void)
{
    WaveSdaRelease();
    __delay_us(5);
    if (!WaveRaiseClock() || !PORTCbits.RC4)
    {
        return false;
    }
    __delay_us(5);
    WaveSdaLow();
    __delay_us(5);
    return !PORTCbits.RC4 && PORTCbits.RC3;
}

static inline bool WaveStop(void)
{
    WaveSclLow();
    __delay_us(5);
    WaveSdaLow();
    __delay_us(5);
    if (!WaveRaiseClock())
    {
        return false;
    }
    __delay_us(5);
    WaveSdaRelease();
    __delay_us(5);
    return (PORTC & WAVE_IDLE) == WAVE_IDLE;
}

static inline bool WaveReleaseWithoutStop(void)
{
    WaveSclLow();
    __delay_us(5);
    WaveSdaRelease();
    __delay_us(5);
    bool sdaReleasedLow = PORTCbits.RC4 && !PORTCbits.RC3;
    bool sclReleased = WaveRaiseClock();
    __delay_us(5);
    return sdaReleasedLow && sclReleased && (PORTC & WAVE_IDLE) == WAVE_IDLE;
}

static inline bool WaveWriteBits(uint8_t value, uint8_t count)
{
    while (count--)
    {
        WaveSclLow();
        if (value & 0x80U) { WaveSdaRelease(); }
        else { WaveSdaLow(); }
        __delay_us(5);
        if (!WaveRaiseClock()) { return false; }
        __delay_us(5);
        WaveSclLow();
        value <<= 1;
    }
    return true;
}

static inline bool WaveReadBits(uint8_t *value, uint8_t count)
{
    *value = 0;
    WaveSdaRelease();
    while (count--)
    {
        __delay_us(5);
        if (!WaveRaiseClock()) { return false; }
        __delay_us(3);
        *value = (uint8_t)((*value << 1) | (PORTCbits.RC4 != 0));
        __delay_us(2);
        WaveSclLow();
    }
    return true;
}

static inline WaveResult WaveWrite(uint8_t value)
{
    uint8_t nack;
    if (!WaveWriteBits(value, 8U) || !WaveReadBits(&nack, 1U))
    {
        return WAVE_TIMEOUT;
    }
    return nack ? WAVE_NACK : WAVE_OK;
}

static inline bool WaveInjectAbort(WaveAbort mode, uint8_t address, uint8_t command, uint8_t data)
{
    if (!WaveStart()) { return false; }
    if (mode == WAVE_START_RELEASE) { return WaveReleaseWithoutStop(); }
    if (mode == WAVE_START_STOP)
    {
        /* SCL remains high throughout the empty START/STOP sequence. */
        WaveSdaRelease();
        __delay_us(5);
        return (PORTC & WAVE_IDLE) == WAVE_IDLE;
    }
    if (mode == WAVE_ADDRESS_PARTIAL_STOP)
    {
        return WaveWriteBits(address, 3U) && WaveStop();
    }
    if (WaveWrite(address) != WAVE_OK) { return false; }
    if (mode == WAVE_ADDRESS_ACK_STOP) { return WaveStop(); }
    if (WaveWrite(command) != WAVE_OK) { return false; }
    if (mode == WAVE_DATA_ACK_STOP)
    {
        return WaveWrite(data) == WAVE_OK && WaveStop();
    }
    if (!WaveWriteBits(data, 3U)) { return false; }
    return mode == WAVE_DATA_PARTIAL_RELEASE ? WaveReleaseWithoutStop() : WaveStop();
}

#endif
