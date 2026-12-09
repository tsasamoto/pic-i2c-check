#ifndef BOARD_BUS_H
#define BOARD_BUS_H

#include <stdbool.h>
#include <stdint.h>

typedef enum
{
    WAVE_START_RELEASE, WAVE_START_STOP, WAVE_ADDRESS_PARTIAL_STOP,
    WAVE_ADDRESS_ACK_STOP, WAVE_DATA_PARTIAL_STOP, WAVE_DATA_PARTIAL_RELEASE,
    WAVE_DATA_ACK_STOP
} WaveAbort;

bool I2C_WaitForTransferEnd(bool waitForBusIdle);
bool I2C_RecoverBus(void);
bool I2C_InjectAbort(WaveAbort mode, uint8_t address, uint8_t command, uint8_t data);
extern volatile uint8_t masterClearPulses;

#endif
