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

typedef enum { WRITE, READ, WRITE_READ, WRITE_ARM_SDA } TransferKind;

volatile TestCounts masterLog[CASE_COUNT];
volatile TestCounts masterStressLog[STRESS_COUNT];
volatile FailureRecord masterNgLog[MASTER_FAILURE_LIMIT];
volatile uint8_t masterNgCount;
volatile uint8_t masterDone;
volatile uint32_t masterRound;
volatile uint8_t masterCase;
volatile uint32_t masterTransfers;

extern volatile i2c_host_event_status_t i2c1Status;
static volatile BusSnapshot pending;
static volatile bool monitoring;
static volatile bool captured;
static BusSnapshot lastSnapshot;
static StopSnapshot lastStop;
static CaseResult result;
static StressResult stress;
static uint8_t writeBuffer[1U + TEST_ECHO_15_LENGTH];
static uint8_t readBuffer[TEST_ECHO_15_LENGTH];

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
        case WRITE_ARM_SDA:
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
    bool completed = started && I2C_WaitForTransferEnd(kind != WRITE_ARM_SDA);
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
    if (!completed)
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
    if (kind == WRITE_ARM_SDA && !lastStop.completed)
    {
        return TEST_TIMEOUT;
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
    writeBuffer[0] = length == TEST_ECHO_8_LENGTH ? TEST_WRITE_ECHO_8 :
                     length == TEST_ECHO_15_LENGTH ? TEST_WRITE_ECHO_15 : TEST_WRITE_DATA;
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

static void PrepareResult(void)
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
}

static void RunCase(TestCase test, uint8_t seed)
{
    PrepareResult();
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
    volatile TestCounts *log = &masterLog[test];
    if (result.pass)
    {
        ++log->passes;
    }
    else
    {
        masterNgLog[masterNgCount].test = masterCase;
        masterNgLog[masterNgCount].detail.basic = result;
        ++masterNgCount;
        ++log->failures;
        /* Restore a clean starting state for the next independent case. */
        if (I2C1_Host.IsBusy() || (PORTC & 0x18U) != 0x18U)
        {
            (void)I2C_RecoverBus();
        }
    }
}

static void SaveStressFault(TransferResult fault)
{
    stress.fault = (uint8_t)fault;
    stress.rawError = lastSnapshot.rawError;
    stress.txPhase = lastSnapshot.txPhase;
    stress.txRemaining = lastSnapshot.txRemaining;
    stress.sspStat = lastSnapshot.sspStat;
    stress.sspCon2 = lastSnapshot.sspCon2;
    stress.lines = lastSnapshot.lines;
    stress.timer4Flag = lastSnapshot.timer4Flag;
    stress.stop = lastStop.completed;
    stress.compareIndex = result.compareIndex;
    stress.expectedByte = result.expectedByte;
    stress.actualByte = result.actualByte;
}

static bool StressRestore(uint8_t seed, bool allowClear)
{
    if (CheckWriteRead(seed, TEST_DATA_CAPACITY, false, &stress.initialWrite, &stress.initialRead))
    {
        return true;
    }
    stress.busClear = I2C_RecoverBus() ? 1U : 0U;
    stress.clearPulses = masterClearPulses;
    bool retried = stress.busClear &&
                   CheckWriteRead(seed, TEST_DATA_CAPACITY, false, &stress.retryWrite, &stress.retryRead);
    return allowClear && retried;
}

static TransferResult CheckRetainedData(uint8_t oldSeed, uint8_t newSeed, uint8_t accepted);

static bool StressAbort(StressCase test, uint8_t seed)
{
    static const WaveAbort modes[] = {
        WAVE_START_RELEASE, WAVE_START_STOP, WAVE_ADDRESS_PARTIAL_STOP,
        WAVE_ADDRESS_ACK_STOP, WAVE_DATA_PARTIAL_STOP, WAVE_DATA_PARTIAL_RELEASE,
        WAVE_DATA_ACK_STOP
    };
    uint8_t recoverySeed = (uint8_t)~seed;
    stress.injection = I2C_InjectAbort(modes[test], TEST_ADDRESS << 1,
                                      TEST_WRITE_DATA, Pattern(recoverySeed, 0)) ? 1U : 0U;
    if (test == STRESS_START_STOP && stress.injection)
    {
        /* Give the MSSP time to register the injected STOP before sampling S/P. */
        __delay_us(8);
        stress.preStartRecovery = 0U;
    }
    stress.sspStat = SSP1STAT;
    stress.sspCon2 = SSP1CON2;
    stress.lines = PORTC & 0x18U;
    bool released = test == STRESS_START_RELEASE || test == STRESS_DATA_PARTIAL_RELEASE;
    stress.stop = (stress.sspStat & 0x10U) != 0U;
    if (stress.preStartRecovery == 0U && (stress.sspStat & 0x18U) == 0x08U &&
        stress.lines == 0x18U && (stress.sspCon2 & 0x1FU) == 0U && !i2c1Status.busy)
    {
        /* The wrapper reports busy because S is set, before any Write starts. */
        stress.preStartRecovery = 1U;
        bool recovered = I2C_RecoverBus();
        stress.clearPulses = masterClearPulses;
        recovered = recovered && !I2C1_Host.IsBusy() &&
                    (SSP1CON2 & 0x1FU) == 0U && (PORTC & 0x18U) == 0x18U;
        stress.busClear = recovered ? 1U : 0U;
        return recovered && CheckWriteRead(recoverySeed, TEST_DATA_CAPACITY, false,
                                          &stress.initialWrite, &stress.initialRead);
    }
    if (!released && stress.injection && stress.stop)
    {
        /* Check the injected frame before a normal Write overwrites the RAM. */
        stress.check = (uint8_t)CheckRetainedData(seed, recoverySeed,
                                                  test == STRESS_DATA_ACK ? 1U : 0U);
    }
    bool restored = StressRestore(recoverySeed, released);
    return stress.injection && restored && stress.stop == !released &&
           (released || stress.check == TEST_OK);
}

static TransferResult CheckRetainedData(uint8_t oldSeed, uint8_t newSeed, uint8_t accepted)
{
    TransferResult status = Transfer(READ, 0U, TEST_DATA_CAPACITY);
    if (status != TEST_OK) { return status; }
    for (uint8_t index = 0; index < TEST_DATA_CAPACITY; ++index)
    {
        uint8_t expected = Pattern(index < accepted ? newSeed : oldSeed, index);
        if (readBuffer[index] != expected)
        {
            stress.compareIndex = index;
            stress.expectedByte = expected;
            stress.actualByte = readBuffer[index];
            return TEST_NO_DATA_MATCH;
        }
    }
    return TEST_OK;
}

static bool StressStuck(StressCase test, uint8_t seed)
{
    bool dataTimeout = test == STRESS_DATA_ACK_TIMEOUT;
    bool sclStuck = test == STRESS_SCL_STUCK || dataTimeout;
    uint8_t recoverySeed = (uint8_t)~seed;
    bool expected;
    if (sclStuck)
    {
        TransferResult fault = WriteData(recoverySeed, TEST_DATA_CAPACITY);
        SaveStressFault(fault);
        expected = fault == TEST_TIMEOUT && stress.timer4Flag && !(stress.lines & 0x08U);
        if (dataTimeout)
        {
            expected = expected && !stress.stop && stress.txPhase == TX_DATA &&
                       stress.txRemaining == TEST_DATA_CAPACITY - TEST_DATA_TIMEOUT_INDEX - 1U;
        }
    }
    else
    {
        /* SDA is pulled low after STOP of the arm command. */
        __delay_us(120);
        stress.sspStat = SSP1STAT;
        stress.sspCon2 = SSP1CON2;
        stress.lines = PORTC & 0x18U;
        expected = stress.lines == 0x08U;
    }

    stress.busClear = I2C_RecoverBus() ? 1U : 0U;
    stress.clearPulses = masterClearPulses;
    if (test == STRESS_SDA_CLEAR_3 || test == STRESS_SDA_CLEAR_9)
    {
        uint8_t pulses = test == STRESS_SDA_CLEAR_3 ? 3U : 9U;
        expected = expected && stress.busClear && stress.clearPulses == pulses;
    }
    else
    {
        expected = expected && !stress.busClear && stress.clearPulses == (sclStuck ? 0U : 9U);
        /* Allow the peer's intentional hold to expire before a second attempt. */
        __delay_ms(85);
        stress.secondClear = I2C_RecoverBus() ? 1U : 0U;
        expected = expected && stress.secondClear;
    }

    if (dataTimeout && stress.secondClear)
    {
        stress.check = (uint8_t)CheckRetainedData(seed, recoverySeed, TEST_DATA_TIMEOUT_INDEX);
        expected = expected && stress.check == TEST_OK;
    }
    bool restored = CheckWriteRead(recoverySeed, TEST_DATA_CAPACITY, false,
                                   &stress.retryWrite, &stress.retryRead);
    return expected && restored;
}

static const uint8_t stressCommands[] = {
    TEST_ARM_SCL_SHORT, TEST_ARM_SDA_CLEAR_3, TEST_ARM_SDA_CLEAR_9, TEST_ARM_SDA_STUCK,
    TEST_ARM_RESTART_CLASH, TEST_ARM_SCL_STUCK, 0U, TEST_ARM_READ_RELEASE,
    TEST_ARM_MIDDLE_NACK, TEST_ARM_LAST_NACK, TEST_ARM_DATA_TIMEOUT
};

static bool ExerciseStress(StressCase test, uint8_t seed)
{
    if (test == STRESS_ECHO_8 || test == STRESS_ECHO_15)
    {
        uint8_t length = test == STRESS_ECHO_8 ? TEST_ECHO_8_LENGTH : TEST_ECHO_15_LENGTH;
        bool passed = CheckWriteRead(seed, length, false, &stress.initialWrite, &stress.initialRead);
        if (!passed) { SaveStressFault((TransferResult)result.otherResult); }
        return passed;
    }

    uint8_t ignoredWrite, ignoredRead;
    bool baseline = CheckWriteRead(seed, TEST_DATA_CAPACITY, false, &ignoredWrite, &ignoredRead);
    stress.baseline = baseline ? TEST_OK : result.otherResult;
    if (!baseline) { return false; }
    if (test <= STRESS_DATA_ACK) { return StressAbort(test, seed); }

    uint8_t command = stressCommands[test - STRESS_SCL_SHORT];
    if (command != 0U)
    {
        writeBuffer[0] = command;
        TransferKind kind = test >= STRESS_SDA_CLEAR_3 && test <= STRESS_SDA_STUCK ? WRITE_ARM_SDA : WRITE;
        stress.arm = (uint8_t)Transfer(kind, 1U, 0U);
        if (stress.arm != TEST_OK)
        {
            SaveStressFault((TransferResult)stress.arm);
            return false;
        }
    }
    if ((test >= STRESS_SDA_CLEAR_3 && test <= STRESS_SDA_STUCK) ||
        test == STRESS_SCL_STUCK || test == STRESS_DATA_ACK_TIMEOUT)
    {
        return StressStuck(test, seed);
    }

    uint8_t recoverySeed = (uint8_t)~seed;
    TransferResult fault;
    bool expected;
    switch (test)
    {
        case STRESS_SCL_SHORT:
            fault = WriteData(recoverySeed, TEST_DATA_CAPACITY);
            SaveStressFault(fault);
            stress.check = (uint8_t)ReadData(recoverySeed, TEST_DATA_CAPACITY, false);
            expected = fault == TEST_OK && stress.stop && stress.check == TEST_OK;
            break;
        case STRESS_RESTART_CLASH:
            writeBuffer[0] = TEST_SELECT_READ;
            fault = Transfer(WRITE_READ, 1U, TEST_DATA_CAPACITY);
            SaveStressFault(fault);
            expected = stress.rawError == I2C_ERROR_BUS_COLLISION;
            break;
        case STRESS_READ_EARLY_END:
            fault = ReadData(seed, 1U, false);
            SaveStressFault(fault);
            expected = fault == TEST_OK && stress.stop;
            break;
        case STRESS_READ_RELEASE:
            fault = ReadData(seed, TEST_DATA_CAPACITY, false);
            SaveStressFault(fault);
            expected = fault == TEST_NO_DATA_MATCH && stress.stop && readBuffer[0] == Pattern(seed, 0) &&
                       readBuffer[1] == 0xFFU && readBuffer[2] == 0xFFU && readBuffer[3] == 0xFFU;
            break;
        default:
        {
            uint8_t accepted = test == STRESS_MIDDLE_NACK ? 1U : TEST_DATA_CAPACITY - 1U;
            fault = WriteData(recoverySeed, TEST_DATA_CAPACITY);
            SaveStressFault(fault);
            stress.check = (uint8_t)CheckRetainedData(seed, recoverySeed, accepted);
            expected = fault == TEST_DATA_NACK && stress.stop &&
                       stress.txRemaining == TEST_DATA_CAPACITY - accepted - 1U && stress.check == TEST_OK;
            break;
        }
    }
    bool restored = StressRestore(recoverySeed, test == STRESS_RESTART_CLASH);
    return expected && restored;
}

static void RunStress(StressCase test, uint8_t seed)
{
    PrepareResult();
    stress = (StressResult){0};
    stress.round = masterRound;
    stress.baseline = stress.arm = stress.injection = stress.fault = stress.check = TEST_NOT_RUN;
    stress.initialWrite = stress.initialRead = stress.busClear = stress.clearPulses = TEST_NOT_RUN;
    stress.secondClear = stress.retryWrite = stress.retryRead = stress.compareIndex = TEST_NOT_RUN;
    stress.preStartRecovery = TEST_NOT_RUN;
    stress.pass = ExerciseStress(test, seed);
    volatile TestCounts *log = &masterStressLog[test];
    if (stress.pass) { ++log->passes; }
    else
    {
        masterNgLog[masterNgCount].test = masterCase;
        masterNgLog[masterNgCount].detail.stress = stress;
        ++masterNgCount;
        ++log->failures;
        if (I2C1_Host.IsBusy() || (PORTC & 0x18U) != 0x18U)
        {
            (void)I2C_RecoverBus();
        }
    }
}

void Master_Run(void)
{
    TMR4_Initialize();
    /* Fosc/4 = 16 MHz. 1:2048 prescaler, 244 counts, 1:16 postscaler = 499.712 ms. */
    T0CON0 = 0x0FU;
    T0CON1 = 0x4BU;
    TMR0H = 243U;
    TMR0L = 0;
    PIR0bits.TMR0IF = 0;
    IPR0bits.TMR0IP = 0;
    PIE0bits.TMR0IE = 1;
    T0CON0bits.T0EN = 1;
    INTCONbits.GIEL = 1;
    INTCONbits.GIEH = 1;
    __delay_ms(250);

    for (masterRound = 1U; ; ++masterRound)
    {
        for (masterCase = 0U; masterCase < CASE_COUNT && masterNgCount < MASTER_FAILURE_LIMIT; ++masterCase)
        {
            RunCase((TestCase)masterCase, (uint8_t)(13U * masterRound + masterCase));
        }
        for (uint8_t index = 0U; index < STRESS_COUNT && masterNgCount < MASTER_FAILURE_LIMIT; ++index)
        {
            masterCase = (uint8_t)(CASE_COUNT + index);
            RunStress((StressCase)index, (uint8_t)(13U * masterRound + masterCase));
        }
        if (masterNgCount == MASTER_FAILURE_LIMIT || masterRound == MASTER_TEST_ROUNDS)
        {
            break;
        }
    }
    PIE0bits.TMR0IE = 0;
    T0CON0bits.T0EN = 0;
    masterDone = 1U;
    for (;;)
    {
        NOP();
    }
}

