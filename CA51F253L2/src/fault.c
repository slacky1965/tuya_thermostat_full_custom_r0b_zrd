#include "include/config.h"
#include "include/stdint.h"
#include "include/fault.h"
#include "include_common/thermostat.h"

/********************************************************************************/
/* Error state of both probes plus the working-range verdict. Everything the     */
/* rest of the firmware needs to know about sensor health comes from here: the   */
/* displayed E-code, the mask sent to the ZT3L and the resync flag.             */
/********************************************************************************/
static uint16_t xdata fault_mask;
static bit fault_changed;                 /* mask differs from what the peer has */
static uint8_t xdata fault_report_needed; /* one-shot resync after a restart     */

/********************************************************************************/
void Fault_Init(void) {
	fault_mask = 0;
	fault_changed = 0;
	fault_report_needed = 1;      /* the peer has no mask after any restart */
}
/********************************************************************************
 * @fn      Fault_UpdateSensor
 *
 * @brief   Commit the verdict of one probe as a single mask write.
 *
 *          The new mask is built from the previous one in ONE comparison
 *          (`next != prev`), so a condition that merely HOLDS - an open probe
 *          staying open, a hot room staying hot - raises no change flag and no
 *          0x29 frame. The pattern this replaces (clear the field, then set the
 *          bit back) flagged a change on every pass while the fault was simply
 *          being held: one frame per second for as long as the probe stayed
 *          dead.
 *
 *          Range bits (high/low) are recomputed here from `prev` as a Schmitt
 *          trigger (see below); they are cleared for every non-OK status.
 *
 * @param   sensor   - TEMP_INTERNAL / TEMP_EXTERNAL
 * @param   st       - status from Temp_ReadC100Status()
 * @param   c100_cal - calibrated temperature, 0.01 degC (0 when st is not OK)
 *
 * @return  None
 */
void Fault_UpdateSensor(uint8_t sensor, temp_status_t st, int16_t c100_cal) {
	uint16_t clear;
	uint16_t e_timeout;
	uint16_t e_short;
	uint16_t e_open;
	uint16_t hi;
	uint16_t lo;
	uint16_t prev;
	uint16_t set;

	/* Public entry point: accept only the two probes. Anything else would fall
	   into the "external" branch and silently clear its bits - and the
	   plausible mistake is real: SENSOR_SRC_IN/OUT share the values 0/1 with
	   TEMP_INTERNAL/EXTERNAL, so only SENSOR_SRC_ALL (2) looks wrong.       */
	if(sensor != TEMP_INTERNAL && sensor != TEMP_EXTERNAL) {
		return;
	}
	prev = fault_mask;

	if(sensor == TEMP_INTERNAL) {
		clear     = FAULT_E1 | FAULT_E2 | FAULT_E5;
		e_timeout = FAULT_E5;
		e_short   = FAULT_E2;
		e_open    = FAULT_E1;
		hi        = FAULT_IN_HI;
		lo        = FAULT_IN_LO;
	}
	else {
		clear     = FAULT_E3 | FAULT_E4 | FAULT_E6;
		e_timeout = FAULT_E6;
		e_short   = FAULT_E4;
		e_open    = FAULT_E3;
		hi        = FAULT_EXT_HI;
		lo        = FAULT_EXT_LO;
	}

	set = 0;
	switch(st) {
	case TEMP_ST_TIMEOUT:
		set = e_timeout;
		break;
	case TEMP_ST_SHORT:
		set = e_short;
		break;
	case TEMP_ST_OPEN:
		set = e_open;
		break;
	case TEMP_ST_OK:
	default:
		/* The sentinel is classified as a timeout before the calibration is
		   added (main.c); the guard keeps that promise if a caller skips it. */
		if(c100_cal == TEMP_ERR) {
			set = e_timeout;
			break;
		}
		/* Range verdict: a Schmitt trigger. Trip ABS_MAX_DEADBAND (2.5 degC)
		   PAST the limit and release only when the reading is back AT the
		   limit, so the hold band (45.00..47.50 / 2.50..5.00) spans ~42
		   pipeline steps and a value parked at the limit can flip neither the
		   bit nor the frame. A merely cold (4 degC) or hot (46 degC) room is
		   not an alarm: "high" fires only on the way to the 48.5 degC cut-off
		   ceiling, and "low" only when the room cannot be heated at all.     */
		if(c100_cal > ABS_MAX_HEATSETPOINT_LIMIT + (int16_t)(ABS_MAX_DEADBAND * 10) ||
		   (((prev & hi) != 0) && c100_cal >= ABS_MAX_HEATSETPOINT_LIMIT)) {
			set |= hi;
		}
		if(c100_cal < ABS_MIN_HEATSETPOINT_LIMIT - (int16_t)(ABS_MAX_DEADBAND * 10) ||
		   (((prev & lo) != 0) && c100_cal <= ABS_MIN_HEATSETPOINT_LIMIT)) {
			set |= lo;
		}
		break;
	}

	fault_mask = (uint16_t)((prev & (uint16_t)~(clear | hi | lo)) | set);
	if(fault_mask != prev) {
		fault_changed = 1;
	}
}
/********************************************************************************/
uint16_t Fault_Mask(void) {
	return fault_mask;
}
/********************************************************************************/
uint8_t Fault_Changed(void) {
	return (uint8_t)fault_changed;
}
/********************************************************************************/
void Fault_ClearChanged(void) {
	fault_changed = 0;
}
/********************************************************************************/
uint8_t Fault_ReportNeeded(void) {
	return fault_report_needed;
}
/********************************************************************************/
void Fault_ReportDone(void) {
	fault_report_needed = 0;
}
/********************************************************************************/
void Fault_RequestReport(void) {
	fault_report_needed = 1;
}
/********************************************************************************
 * @fn      Fault_DisplayCodeFor
 *
 * @brief   Highest-priority E-code visible for the selected source: the code is
 *          the digit drawn next to "E" (1..6), 0xFF means there is nothing to
 *          show and the temperature keeps the digits.
 *
 * @param   src - SENSOR_SRC_IN / SENSOR_SRC_OUT / SENSOR_SRC_ALL
 *
 * @return  1..6 = code, 0xFF = none
 */
uint8_t Fault_DisplayCodeFor(uint8_t src) {
	uint16_t m;
	uint8_t i;

	/* The display must not announce a probe the user does not use: IN hides
	   the external codes, OU the internal ones, AL watches both (the pair
	   drives the law). Bit values: E1 0x02, E2 0x04, E5 0x20 / E3 0x08,
	   E4 0x10, E6 0x40.                                                    */
	if(src == SENSOR_SRC_IN)       m = fault_mask & 0x26;
	else if(src == SENSOR_SRC_OUT) m = fault_mask & 0x58;
	else                           m = fault_mask & 0x7E;

	/* E1..E6 occupy bits 1..6, so shift them down once and walk the loop:
	   the priority order comes from the bit order, and one loop is smaller
	   than six compare/return pairs.                                        */
	m >>= 1;
	for(i = 1; i <= 6; i++) {
		if(m & 1u) {
			return i;
		}
		m >>= 1;
	}
	return 0xFF;
}
