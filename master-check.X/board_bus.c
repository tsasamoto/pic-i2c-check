/* I2C wait and bus recovery extracted from MAIN i2c.c. */
#include <xc.h>
#include "mcc_generated_files/system/clock.h"
#include "mcc_generated_files/system/pins.h"
#include "mcc_generated_files/i2c_host/mssp1.h"
#include "board/timer/tmr4.h"
#include "board_bus.h"
#include "gpio_wave.h"

extern volatile i2c_host_event_status_t i2c1Status;
volatile uint8_t masterClearPulses;

bool I2C_InjectAbort(WaveAbort mode, uint8_t address, uint8_t command, uint8_t data)
{
    if (I2C1_Host.IsBusy() || (PORTC & WAVE_IDLE) != WAVE_IDLE) { return false; }

    /* Keep the MSSP input connected to observe START/STOP. Only take over
       the pin drivers while emitting the deliberately incomplete transfer. */
    uint8_t highEnabled = INTCONbits.GIEH;
    INTCONbits.GIEH = 0;
    WaveSetup();
    RC3PPS = 0;
    RC4PPS = 0;
    bool injected = WaveInjectAbort(mode, address, command, data);
    WaveSdaRelease();
    WaveSclRelease();
    RC3PPS = 0x0D;
    RC4PPS = 0x0E;
    PIR3bits.SSP1IF = 0;
    PIR3bits.BCL1IF = 0;
    INTCONbits.GIEH = highEnabled;
    return injected;
}
// Wait for an I2C transaction to finish. Timer4 is configured for about 50 ms.
bool I2C_WaitForTransferEnd(bool waitForBusIdle)
{
    TMR4_Stop();
    TMR4_Write(0);
    PIR4bits.TMR4IF = 0;
    TMR4_Start();

    /* The armed SDA fault can pull SDA low and set S after STOP. */
    while (i2c1Status.busy ||
           (waitForBusIdle && (I2C1_Host.IsBusy() || (SSP1CON2 & 0x1FU) != 0U ||
                              IO_RC3_GetValue() == 0 || IO_RC4_GetValue() == 0)))
    {
        if (PIR4bits.TMR4IF != 0)
        {
            TMR4_Stop();
            return(false);
        }
    }

    TMR4_Stop();
    PIR4bits.TMR4IF = 0;
    return(true);
}

// Release a client which is holding SDA low, then reinitialize MSSP1.
bool I2C_RecoverBus(void)
{
    bool recovered = false;
    masterClearPulses = 0;

    uint8_t highEnabled = INTCONbits.GIEH;
    INTCONbits.GIEH = 0;
    // End the MCC driver's current transaction and clear its busy state.
    I2C1_ERROR_ISR();
    I2C1_Host.Deinitialize();
    PIR3bits.SSP1IF = 0;
    INTCONbits.GIEH = highEnabled;

    // Disconnect MSSP outputs while RC3/RC4 are controlled as GPIO.
    RC3PPS = 0;
    RC4PPS = 0;
    IO_RC3_SetDigitalMode();
    IO_RC4_SetDigitalMode();
    IO_RC3_SetLow();
    IO_RC4_SetLow();
    IO_RC3_SetOpenDrain();
    IO_RC4_SetOpenDrain();
    IO_RC3_SetDigitalInput();
    IO_RC4_SetDigitalInput();
    __delay_us(5);

    // SCL held low cannot be recovered by sending clock pulses.
    for (uint8_t wait = 0; IO_RC3_GetValue() == 0; wait++)
    {
        if (wait >= 200)
        {
            goto RestoreMSSP;
        }
        __delay_us(5);
    }

    // A client may be waiting for the remaining clocks of a byte.
    for (uint8_t pulse = 0; (pulse < 9) && (IO_RC4_GetValue() == 0); pulse++)
    {
        IO_RC3_SetDigitalOutput();
        __delay_us(5);
        if (!WaveRaiseClock()) { goto RestoreMSSP; }
        ++masterClearPulses;
        __delay_us(5);
    }

    if ((IO_RC3_GetValue() != 0) && (IO_RC4_GetValue() != 0))
    {
        // Generate a STOP condition: SDA low, SCL high, then SDA high.
        IO_RC3_SetDigitalOutput();
        __delay_us(5);
        IO_RC4_SetDigitalOutput();
        __delay_us(5);
        IO_RC3_SetDigitalInput();
        __delay_us(5);
        IO_RC4_SetDigitalInput();
        __delay_us(5);
        recovered = ((IO_RC3_GetValue() != 0) && (IO_RC4_GetValue() != 0));
    }

RestoreMSSP:
    IO_RC3_SetDigitalInput();
    IO_RC4_SetDigitalInput();
    RC3PPS = 0x0D;
    RC4PPS = 0x0E;
    I2C1_Host.Initialize();
    (void)I2C1_Host.ErrorGet();  // Discard the synthetic error used to reset the driver.
    return(recovered);
}





