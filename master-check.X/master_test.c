#include <xc.h>
#include <stdbool.h>
#include <stdint.h>
#include "mcc_generated_files/system/clock.h"
#include "mcc_generated_files/system/pins.h"
#include "mcc_generated_files/i2c_host/mssp1.h"
#include "board/timer/tmr4.h"
#include "board_bus.h"
#include "master_test.h"
#include "test_protocol.h"

typedef enum { WRITE, READ, WRITE_READ } TransferKind;

volatile CaseLog masterLog[CASE_COUNT];
volatile uint8_t masterDone;
volatile uint8_t masterRound;
volatile uint8_t masterCase;
volatile uint16_t masterTransfers;

extern volatile i2c_host_event_status_t i2c1Status;
static volatile BusSnapshot pending;
static volatile bool monitoring;
static volatile bool captured;
static BusSnapshot lastSnapshot;
static StopSnapshot lastStop;
static CaseResult result;
static uint8_t writeBuffer[1U + TEST_DATA_CAPACITY];
static uint8_t readBuffer[TEST_DATA_CAPACITY];

void Master_CaptureDriverError(uint8_t error, uint8_t state)
{
    if (!monitoring || captured)
    {
        return;
    }
    pending.rawError = error;
    pending.txPhase = (uint8_t)masterTxPhase;
    pending.state = state;
    pending.sspStat = SSP1STAT;
    pending.sspCon1 = SSP1CON1;
    pending.sspCon2 = SSP1CON2;
    pending.pir3 = PIR3;
    pending.lines = PORTC & 0x18U;
    pending.timer4Flag = PIR4bits.TMR4IF;
    pending.txRemaining = (uint8_t)i2c1Status.writeLength;
    pending.rxRemaining = (uint8_t)i2c1Status.readLength;
    captured = true;
}

static TransferResult Transfer(TransferKind kind, uint8_t writeLength, uint8_t readLength)
{
    /* Allow an idle interval between STOP and the next transfer. */
    __delay_us(8);
    captured = false;
    monitoring = true;
    ++masterTransfers;

    bool started;
    switch (kind)
    {
        case WRITE:
            started = I2C1_Host.Write(TEST_ADDRESS, writeBuffer, writeLength);
            break;
        case READ:
            started = I2C1_Host.Read(TEST_ADDRESS, readBuffer, readLength);
            break;
        default:
            started = I2C1_Host.WriteRead(TEST_ADDRESS, writeBuffer, writeLength,
                                        readBuffer, readLength);
            break;
    }
    bool idle = started && I2C_WaitForIdle();
    uint8_t highEnabled = INTCONbits.GIEH;
    INTCONbits.GIEH = 0;
    i2c_host_error_t raw = I2C_ERROR_NONE;
    if (started)
    {
        raw = I2C1_Host.ErrorGet();
    }
    Master_CaptureDriverError(raw, (uint8_t)i2c1Status.state);
    lastSnapshot = pending;
    lastStop = (StopSnapshot){0};
    if (started)
    {
        lastStop = masterStop;
        if (lastStop.requested && !lastStop.completed)
        {
            lastStop.sspStat = SSP1STAT;
            lastStop.sspCon2 = SSP1CON2;
            lastStop.lines = PORTC & 0x18U;
        }
    }
    monitoring = false;
    INTCONbits.GIEH = highEnabled;

    if (!started)
    {
        return TEST_NOT_STARTED;
    }
    if (!idle)
    {
        return TEST_TIMEOUT;
    }
    if (raw == I2C_ERROR_BUS_COLLISION)
    {
        return TEST_BUS_COLLISION;
    }
    if (raw == I2C_ERROR_ADDR_NACK)
    {
        return TEST_ADDRESS_NACK;
    }
    if (raw == I2C_ERROR_DATA_NACK)
    {
        return TEST_DATA_NACK;
    }
    return TEST_OK;
}

static void NoteOtherError(TransferResult status)
{
    if (status != TEST_OK && result.otherResult == TEST_NOT_RUN)
    {
        result.firstOtherError = lastSnapshot;
        result.otherResult = (uint8_t)status;
    }
}

static uint8_t Pattern(uint8_t seed, uint8_t index)
{
    return seed ^ (uint8_t)(0x5BU + 0x35U * index);
}

static TransferResult WriteData(uint8_t seed, uint8_t length)
{
    writeBuffer[0] = TEST_WRITE_DATA;
    for (uint8_t index = 0; index < length; ++index)
    {
        writeBuffer[index + 1U] = Pattern(seed, index);
    }
    return Transfer(WRITE, length + 1U, 0U);
}

static TransferResult ReadData(uint8_t seed, uint8_t length, bool combined)
{
    for (uint8_t index = 0; index < length; ++index)
    {
        readBuffer[index] = (uint8_t)~Pattern(seed, index);
    }
    writeBuffer[0] = TEST_SELECT_READ;
    TransferResult status = Transfer(combined ? WRITE_READ : READ, combined ? 1U : 0U, length);
    if (status != TEST_OK)
    {
        return status;
    }
    for (uint8_t index = 0; index < length; ++index)
    {
        uint8_t expected = Pattern(seed, index);
        if (readBuffer[index] != expected)
        {
            if (result.compareIndex == TEST_NOT_RUN)
            {
                result.compareIndex = index;
                result.expectedByte = expected;
                result.actualByte = readBuffer[index];
            }
            return TEST_NO_DATA_MATCH;
        }
    }
    return TEST_OK;
}

static bool CheckWriteRead(uint8_t seed, uint8_t length, bool combined,
                           uint8_t *writeResult, uint8_t *readResult)
{
    TransferResult status = WriteData(seed, length);
    *writeResult = (uint8_t)status;
    if (status == TEST_OK)
    {
        status = ReadData(seed, length, combined);
        *readResult = (uint8_t)status;
    }
    NoteOtherError(status);
    return status == TEST_OK;
}

static bool RunFault(TestCase test, uint8_t seed)
{
    uint8_t discardedWrite;
    uint8_t discardedRead;
    bool ready = CheckWriteRead(seed, TEST_DATA_CAPACITY, false, &discardedWrite, &discardedRead);
    result.baseline = ready ? TEST_OK : result.otherResult;
    if (!ready)
    {
        return false;
    }
    writeBuffer[0] = test == CASE_DATA_NACK ? TEST_ARM_DATA_NACK :
                     test == CASE_SCL_TIMEOUT ? TEST_ARM_SCL_TIMEOUT : TEST_ARM_ADDRESS_NACK;
    TransferResult status = Transfer(WRITE, 1U, 0U);
    result.arm = (uint8_t)status;
    NoteOtherError(status);
    if (status != TEST_OK)
    {
        return false;
    }

    uint8_t recoverySeed = (uint8_t)~seed;
    if (test == CASE_ADDRESS_NACK_READ)
    {
        status = Transfer(READ, 0U, 1U);
    }
    else
    {
        status = WriteData(recoverySeed, TEST_DATA_CAPACITY);
    }
    result.fault = (uint8_t)status;
    result.faultSnapshot = lastSnapshot;
    result.faultStop = lastStop;

    /* Require the first STOP, before starting a new transfer or bus recovery. */
    bool stopComplete = result.faultStop.completed != 0U;
    bool expected = status == TEST_ADDRESS_NACK && stopComplete;
    if (test == CASE_DATA_NACK)
    {
        expected = status == TEST_DATA_NACK && stopComplete;
        TransferResult check = ReadData(seed, TEST_DATA_CAPACITY, false);
        result.rejectedDataCheck = (uint8_t)check;
        NoteOtherError(check);
        expected = expected && check == TEST_OK;
    }
    if (test == CASE_SCL_TIMEOUT)
    {
        expected = status == TEST_TIMEOUT && !(result.faultSnapshot.lines & 0x08U);
        /* The peer holds the line for about 80 ms. The wait above is ~51 ms. */
        __delay_ms(40);
    }

    bool clean = CheckWriteRead(recoverySeed, TEST_DATA_CAPACITY, false,
                               &result.initialWrite, &result.initialRead);
    if (!clean)
    {
        result.busClear = I2C_RecoverBus() ? 1U : 0U;
        if (result.busClear == 1U)
        {
            (void)CheckWriteRead(recoverySeed, TEST_DATA_CAPACITY, false,
                                 &result.retryWrite, &result.retryRead);
        }
    }
    return expected && (clean || (test == CASE_SCL_TIMEOUT &&
                        result.retryWrite == TEST_OK && result.retryRead == TEST_OK));
}

static void RunCase(TestCase test, uint8_t seed)
{
    result = (CaseResult){0};
    result.round = masterRound;
    result.baseline = TEST_NOT_RUN;
    result.arm = TEST_NOT_RUN;
    result.fault = TEST_NOT_RUN;
    result.initialWrite = TEST_NOT_RUN;
    result.initialRead = TEST_NOT_RUN;
    result.rejectedDataCheck = TEST_NOT_RUN;
    result.busClear = TEST_NOT_RUN;
    result.retryWrite = TEST_NOT_RUN;
    result.retryRead = TEST_NOT_RUN;
    result.otherResult = TEST_NOT_RUN;
    result.compareIndex = TEST_NOT_RUN;

    if (test <= CASE_REPEATED_START)
    {
        uint8_t length = test == CASE_SINGLE_BYTE ? 1U : TEST_DATA_CAPACITY;
        result.pass = CheckWriteRead(seed, length, test == CASE_REPEATED_START,
                                    &result.initialWrite, &result.initialRead);
    }
    else
    {
        result.pass = RunFault(test, seed);
    }
    volatile CaseLog *log = &masterLog[test];
    log->last = result;
    if (result.pass)
    {
        ++log->passes;
    }
    else
    {
        if (log->failures == 0U)
        {
            log->firstFailure = result;
        }
        ++log->failures;
        /* Restore a clean starting state for the next independent case. */
        if (I2C1_Host.IsBusy() || (PORTC & 0x18U) != 0x18U)
        {
            (void)I2C_RecoverBus();
        }
    }
}

void Master_Run(void)
{
    TMR4_Initialize();
    INTCONbits.GIEL = 1;
    INTCONbits.GIEH = 1;
    __delay_ms(250);

    for (masterRound = 1U; masterRound <= MASTER_TEST_ROUNDS; ++masterRound)
    {
        for (masterCase = 0U; masterCase < CASE_COUNT; ++masterCase)
        {
            RunCase((TestCase)masterCase, (uint8_t)(13U * masterRound + masterCase));
        }
    }
    masterRound = MASTER_TEST_ROUNDS;
    masterDone = 1U;
    for (;;)
    {
        NOP();
    }
}

