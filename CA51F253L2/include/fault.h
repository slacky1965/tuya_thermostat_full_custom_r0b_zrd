#ifndef _FAULT_H_
#define _FAULT_H_
#include "include/stdint.h"
#include "include/sensor_ntc.h"

/********************************************************************************/
/* Sensor / system fault mask: the single source of truth for the error state.  */
/* CA51 publishes it to the ZT3L as LNK_CMD_FAULT (0x29, u16 BE); the ZT3L      */
/* turns the bits into ZCL Alarms. Bit assignment is shared with the other      */
/* trees (r02/r05): E-codes in bits 1..6, out-of-range temperatures in 10..13.  */
/*                                                                              */
/* A bit means the condition is ACTIVE now and is cleared when the probe/range  */
/* recovers. E0 is deliberately absent: nothing can raise it, and ROM is       */
/* scarce - a future system error gets its own bit and code then.              */
/********************************************************************************/
#define FAULT_E1        ((uint16_t)0x0002)   /* internal NTC open            */
#define FAULT_E2        ((uint16_t)0x0004)   /* internal NTC short           */
#define FAULT_E3        ((uint16_t)0x0008)   /* external NTC open            */
#define FAULT_E4        ((uint16_t)0x0010)   /* external NTC short           */
#define FAULT_E5        ((uint16_t)0x0020)   /* internal NTC ADC timeout     */
#define FAULT_E6        ((uint16_t)0x0040)   /* external NTC ADC timeout     */
#define FAULT_IN_HI     ((uint16_t)0x0400)   /* internal above 45.00 degC    */
#define FAULT_IN_LO     ((uint16_t)0x0800)   /* internal below 5.00 degC     */
#define FAULT_EXT_HI    ((uint16_t)0x1000)   /* external above 45.00 degC    */
#define FAULT_EXT_LO    ((uint16_t)0x2000)   /* external below 5.00 degC     */

void     Fault_Init(void);
void     Fault_UpdateSensor(uint8_t sensor, temp_status_t st, int16_t c100_cal);
uint16_t Fault_Mask(void);
uint8_t  Fault_Changed(void);
void     Fault_ClearChanged(void);
uint8_t  Fault_DisplayCodeFor(uint8_t src);   /* 0xFF = no code to show        */
uint8_t  Fault_ReportNeeded(void);
void     Fault_ReportDone(void);
void     Fault_RequestReport(void);

#endif
