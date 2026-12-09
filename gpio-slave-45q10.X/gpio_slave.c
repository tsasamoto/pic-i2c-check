#include <xc.h>
#include <stdbool.h>
#include <stdint.h>
#include "test_protocol.h"

#define _XTAL_FREQ 64000000UL
#define SCL_MASK 0x08U
#define SDA_MASK 0x10U
#define BUS_MASK (SCL_MASK | SDA_MASK)
#define SCL_LOW()     (TRISCbits.TRISC3 = 0)
#define SCL_RELEASE() (TRISCbits.TRISC3 = 1)
#define SDA_LOW()     (TRISCbits.TRISC4 = 0)
#define SDA_RELEASE() (TRISCbits.TRISC4 = 1)
#define EXPIRED()     (PIR4bits.TMR4IF != 0)

typedef enum
{
    BUS_OK, BUS_START, BUS_STOP, BUS_TIMEOUT, BUS_NACK
} BusResult;

/* Visible in the debugger. Modified only with interrupts disabled. */
volatile uint8_t slaveArmedFault;
volatile uint8_t slaveLastFault;
volatile uint8_t slaveData[TEST_DATA_CAPACITY];
static uint8_t echoData[TEST_ECHO_15_LENGTH];
static uint8_t echoLength;
volatile uint16_t slaveInjectedCount;

static void StartDeadline(void)
{
    T4CONbits.TMR4ON = 0;
    T4TMR = 0;
    PIR4bits.TMR4IF = 0;
    T4CONbits.TMR4ON = 1;
}

static void WaitStart(void)
{
    for (;;)
    {
        while ((PORTC & BUS_MASK) != BUS_MASK)
        {
        }

        uint8_t pins;
        do
        {
            pins = PORTC & BUS_MASK;
        } while (pins == BUS_MASK);
        if (pins == SCL_MASK)
        {
            return;
        }
    }
}

static BusResult HoldAfterFalling(void)
{
    while (PORTCbits.RC3)
    {
        if (EXPIRED())
        {
            return BUS_TIMEOUT;
        }
    }
    /* Take over SCL while the controller is still driving it low. */
    SCL_LOW();
    return BUS_OK;
}

static BusResult ReadBit(uint8_t *value)
{
    SCL_RELEASE();
    uint8_t sample;
    while (!((sample = PORTC) & SCL_MASK))
    {
        if (EXPIRED())
        {
            return BUS_TIMEOUT;
        }
    }

    uint8_t now;
    if (sample & SDA_MASK)
    {
        while ((now = PORTC) & SCL_MASK)
        {
            if (!(now & SDA_MASK))
            {
                /* Acquire SCL before handing off a repeated START. */
                return HoldAfterFalling() == BUS_OK ? BUS_START : BUS_TIMEOUT;
            }
            if (EXPIRED())
            {
                return BUS_TIMEOUT;
            }
        }
    }
    else
    {
        while ((now = PORTC) & SCL_MASK)
        {
            if (now & SDA_MASK)
            {
                return BUS_STOP;
            }
            if (EXPIRED())
            {
                return BUS_TIMEOUT;
            }
        }
    }
    /* Hold before updating the byte, especially before clock 9 (ACK). */
    SCL_LOW();
    *value = (uint8_t)((*value << 1) | ((sample & SDA_MASK) != 0U));
    return BUS_OK;
}

static BusResult ReceiveByte(uint8_t *value)
{
    *value = 0;
    for (uint8_t bit = 0; bit < 8U; ++bit)
    {
        BusResult result = ReadBit(value);
        if (result != BUS_OK)
        {
            return result;
        }
    }
    return BUS_OK;
}

static BusResult DriveClockedBit(bool released)
{
    if (released)
    {
        SDA_RELEASE();
    }
    else
    {
        SDA_LOW();
    }
    /* Settle SDA before releasing the stretched clock for data or ACK. */
    __delay_us(1);
    SCL_RELEASE();
    while (!PORTCbits.RC3)
    {
        if (EXPIRED())
        {
            return BUS_TIMEOUT;
        }
    }
    return HoldAfterFalling();
}

static BusResult SendAck(bool ack)
{
    BusResult result = DriveClockedBit(!ack);
    SDA_RELEASE();
    return result;
}

static BusResult SendByte(uint8_t data)
{
    for (uint8_t mask = 0x80U; mask != 0U; mask >>= 1)
    {
        BusResult result = DriveClockedBit((data & mask) != 0U);
        if (result != BUS_OK)
        {
            return result;
        }
    }
    SDA_RELEASE();
    __delay_us(1);

    uint8_t nack = 0;
    BusResult result = ReadBit(&nack);
    if (result != BUS_OK)
    {
        return result;
    }
    if (nack)
    {
        return BUS_NACK;
    }
    return BUS_OK;
}

static void RecordFault(uint8_t fault)
{
    slaveLastFault = fault;
    ++slaveInjectedCount;
}

static BusResult HoldSdaAfterStop(uint8_t command)
{
    BusResult result = SendAck(true);
    if (result != BUS_OK) { return result; }
    uint8_t unused;
    result = ReceiveByte(&unused);
    if (result != BUS_STOP) { return result; }

    __delay_us(30);
    StartDeadline();
    RecordFault(command);
    SDA_LOW();

    uint8_t remaining = command == TEST_ARM_SDA_CLEAR_3 ? 3U :
                        command == TEST_ARM_SDA_CLEAR_9 ? 9U : 0U;
    if (remaining == 0U)
    {
        /* Keep SDA low long enough to reject a full nine-pulse bus clear. */
        while (!EXPIRED()) { }
    }
    while (remaining != 0U && !EXPIRED())
    {
        while (PORTCbits.RC3 && !EXPIRED()) { }
        while (!PORTCbits.RC3 && !EXPIRED()) { }
        --remaining;
    }
    SDA_RELEASE();
    return BUS_STOP;
}

static BusResult HoldSclBeforeAck(uint8_t fault)
{
    /* ReceiveByte already holds SCL low after the eighth falling edge. */
    RecordFault(fault);
    SDA_RELEASE();
    if (fault == TEST_ARM_SCL_TIMEOUT) { __delay_ms(TEST_SCL_HOLD_MS); }
    else { __delay_ms(TEST_SCL_STUCK_MS); }
    SCL_RELEASE();
    return BUS_TIMEOUT;
}

static BusResult ServeWrite(uint8_t fault)
{
    uint8_t command;
    BusResult result = ReceiveByte(&command);
    if (result != BUS_OK)
    {
        return result;
    }

    echoLength = 0U;
    if (command == TEST_WRITE_ECHO_8 || command == TEST_WRITE_ECHO_15)
    {
        uint8_t length = command == TEST_WRITE_ECHO_8 ? TEST_ECHO_8_LENGTH : TEST_ECHO_15_LENGTH;
        result = SendAck(true);
        for (uint8_t index = 0; index < length && result == BUS_OK; ++index)
        {
            result = ReceiveByte(&echoData[index]);
            if (result == BUS_OK) { result = SendAck(true); }
        }
        if (result == BUS_OK)
        {
            uint8_t extra;
            result = ReceiveByte(&extra);
            if (result == BUS_STOP) { echoLength = length; }
            if (result == BUS_OK)
            {
                (void)SendAck(false);
                return BUS_NACK;
            }
        }
        return result;
    }

    switch (command)
    {
        case TEST_ARM_ADDRESS_NACK:
        case TEST_ARM_DATA_NACK:
        case TEST_ARM_SCL_TIMEOUT:
        case TEST_ARM_SCL_SHORT:
        case TEST_ARM_RESTART_CLASH:
        case TEST_ARM_SCL_STUCK:
        case TEST_ARM_READ_RELEASE:
        case TEST_ARM_MIDDLE_NACK:
        case TEST_ARM_LAST_NACK:
        case TEST_ARM_DATA_TIMEOUT:
            slaveArmedFault = command;
            return SendAck(true);
        case TEST_ARM_SDA_CLEAR_3:
        case TEST_ARM_SDA_CLEAR_9:
        case TEST_ARM_SDA_STUCK:
            return HoldSdaAfterStop(command);
        case TEST_SELECT_READ:
            result = SendAck(true);
            if (result == BUS_OK)
            {
                if (fault == TEST_ARM_RESTART_CLASH)
                {
                    RecordFault(fault);
                    /* Force SDA low while the master attempts its Sr. */
                    SDA_LOW();
                    SCL_RELEASE();
                    __delay_ms(2);
                    SDA_RELEASE();
                    return BUS_TIMEOUT;
                }
                /* Observe the START/STOP after the command, including Sr. */
                uint8_t unused;
                result = ReceiveByte(&unused);
            }
            return result;
        case TEST_WRITE_DATA:
            break;
        default:
            (void)SendAck(false);
            return BUS_NACK;
    }

    result = SendAck(true);
    for (uint8_t index = 0; index < TEST_DATA_CAPACITY && result == BUS_OK; ++index)
    {
        uint8_t data;
        result = ReceiveByte(&data);
        if (result != BUS_OK)
        {
            return result;
        }
        if ((fault == TEST_ARM_DATA_NACK && index == 0U) ||
            (fault == TEST_ARM_MIDDLE_NACK && index == 1U) ||
            (fault == TEST_ARM_LAST_NACK && index == TEST_DATA_CAPACITY - 1U))
        {
            RecordFault(fault);
            (void)SendAck(false);
            return BUS_NACK;
        }
        if (fault == TEST_ARM_DATA_TIMEOUT && index == TEST_DATA_TIMEOUT_INDEX)
        {
            return HoldSclBeforeAck(fault);
        }
        slaveData[index] = data;
        result = SendAck(true);
    }
    if (result == BUS_OK)
    {
        /* Release SCL and detect the normal STOP or a repeated START. */
        uint8_t extra;
        result = ReceiveByte(&extra);
        if (result == BUS_OK)
        {
            (void)SendAck(false);
            return BUS_NACK;
        }
    }
    return result;
}

static BusResult ServeAddress(void)
{
    uint8_t address;
    BusResult result = ReceiveByte(&address);
    if (result != BUS_OK)
    {
        return result;
    }
    if ((address >> 1) != TEST_ADDRESS)
    {
        (void)SendAck(false);
        return BUS_NACK;
    }

    uint8_t fault = slaveArmedFault;
    slaveArmedFault = 0;
    if (fault == TEST_ARM_ADDRESS_NACK)
    {
        RecordFault(fault);
        (void)SendAck(false);
        return BUS_NACK;
    }
    if (fault == TEST_ARM_SCL_TIMEOUT || fault == TEST_ARM_SCL_STUCK)
    {
        return HoldSclBeforeAck(fault);
    }
    if (fault == TEST_ARM_SCL_SHORT)
    {
        RecordFault(fault);
        __delay_ms(2);
    }

    result = SendAck(true);
    if (result != BUS_OK)
    {
        return result;
    }
    if (!(address & 1U))
    {
        return ServeWrite(fault);
    }
    if (echoLength != 0U)
    {
        uint8_t length = echoLength;
        echoLength = 0U;
        for (uint8_t index = 0; index < length && result == BUS_OK; ++index)
        {
            result = SendByte(echoData[index]);
        }
        while (result == BUS_OK) { result = SendByte(0xFFU); }
        return result;
    }
    uint8_t index = 0;
    bool releaseData = fault == TEST_ARM_READ_RELEASE;
    if (releaseData) { RecordFault(fault); }
    do
    {
        result = SendByte(releaseData && index != 0U ? 0xFFU : slaveData[index]);
        index = (uint8_t)((index + 1U) & (TEST_DATA_CAPACITY - 1U));
    } while (result == BUS_OK);
    return result;
}

void main(void)
{
    INTCONbits.GIE = 0;
    /* Unused GPIOs are digital inputs with weak pull-ups. RE3 is MCLR. */
    TRISA = TRISB = TRISC = TRISD = 0xFFU;
    TRISE = 0x07U;
    ANSELA = ANSELB = ANSELC = ANSELD = ANSELE = 0;
    WPUA = WPUB = WPUD = 0xFFU;
    WPUE = 0x07U;
    WPUC = (uint8_t)~BUS_MASK;
    ODCONC |= SCL_MASK | SDA_MASK;
    SCL_RELEASE();
    SDA_RELEASE();
    LATC &= (uint8_t)~(SCL_MASK | SDA_MASK);

    /* Same approximately 51 ms transfer deadline as board Timer4. */
    T4CLKCON = 0x05;
    T4HLT = 0x08;
    T4RST = 0;
    T4PR = 0x18;
    T4CON = 0x60;

    for (;;)
    {
        WaitStart();
        StartDeadline();
        if (HoldAfterFalling() == BUS_OK)
        {
            while (ServeAddress() == BUS_START)
            {
            }
        }
        SDA_RELEASE();
        SCL_RELEASE();
    }
}
