#include "app_main.h"
#include "app_fault.h"
#include "zcl_include.h"

u16 zcl_attr_alarmCount = 0;

extern zcl_alarmTable_t g_zcl_alarmTab[];
extern void zcl_alarm_alarmTabClear(void);
extern void zcl_alarm_clearAlarmEntry(zcl_alarmTable_t *pAlarmTab);
/* Not exported by zcl_alarm.h - the same extern pattern as above.             */
extern zcl_alarmTable_t *zcl_alarm_findAlarmTab(u8 endpoint, u8 alarmCode, u16 clusterId);
extern void zcl_alarm_removeAllAlarmEntries(u8 endpoint);

#define FAULT_E0        0x0001u
#define FAULT_E1        0x0002u
#define FAULT_E2        0x0004u
#define FAULT_E3        0x0008u
#define FAULT_E4        0x0010u
#define FAULT_E5        0x0020u
#define FAULT_E6        0x0040u
#define FAULT_E7        0x0080u   /* reserved */
#define FAULT_IN_HI     0x0400u
#define FAULT_IN_LO     0x0800u
#define FAULT_EXT_HI    0x1000u
#define FAULT_EXT_LO    0x2000u

#define ALARM_RETRY_15S_US  (15 * 1000 * 1000)
#define ALARM_RETRY_60S_US  (60 * 1000 * 1000)
/* Table reconciliation (restore entries consumed by GetAlarm, resend anything   */
/* the coordinator has not got) runs at most this often - see App_Fault_Tick().  */
#define ALARM_ENSURE_PERIOD_US (1000 * 1000)

#define ALARM_SNAP_IDLE     0
#define ALARM_SNAP_RETRY15  1
#define ALARM_SNAP_PERIODIC 2
#define ALARM_SNAP_FINAL    3

static u16 app_fault_mask;
static u8 alarm_snapshot_state;
static u8 alarm_sync_seen;
static u32 alarm_snapshot_ref;
static u32 alarm_snapshot_period_us;
static u32 alarm_ensure_ref;

static void alarm_dst(epInfo_t *dst) {
	TL_SETSTRUCTCONTENT(*dst, 0);
	dst->dstAddrMode = APS_SHORT_DSTADDR_WITHEP;
	dst->dstAddr.shortAddr = 0x0000;
	dst->dstEp = 1;
	dst->profileId = 0x0104;
}

static zcl_alarmTable_t *alarm_find(u8 code, u16 cluster_id) {
	for(u8 i = 0; i < ZCL_ALARM_TABLE_NUM; i++) {
		zcl_alarmTable_t *e = &g_zcl_alarmTab[i];
		if(e->used && e->endpoint == APP_ENDPOINT1 &&
		   e->alarm.alarmCode == code && e->alarm.clusterId == cluster_id) {
			return e;
		}
	}
	return NULL;
}

static u16 alarm_count_active(void) {
	u16 n = 0;

	for(u8 i = 0; i < ZCL_ALARM_TABLE_NUM; i++) {
		if(g_zcl_alarmTab[i].used && g_zcl_alarmTab[i].endpoint == APP_ENDPOINT1) {
			n++;
		}
	}
	return n;
}

/* AlarmCount has to track the table itself, not the snapshot schedule: a reset
   (ResetAlarm / ResetAllAlarms) or a cleared fault must be visible on the very
   next attribute read, without waiting for the 15/60 s snapshot.             */
static void alarm_count_update(void) {
	zcl_attr_alarmCount = alarm_count_active();
}

static void alarm_count_report(void) {
	epInfo_t dst;

	alarm_dst(&dst);
	zcl_sendReportCmd(APP_ENDPOINT1, &dst, TRUE, ZCL_FRAME_SERVER_CLIENT_DIR,
	                  ZCL_CLUSTER_GEN_ALARMS, ZCL_ATTRID_ALARM_COUNT,
	                  ZCL_DATA_TYPE_UINT16, (u8 *)&zcl_attr_alarmCount);
}

static u8 alarm_ensure(u8 code, u16 cluster_id) {
	epInfo_t dst;
	alarm_t alarm;

	if(alarm_find(code, cluster_id)) {
		return 0;
	}
	if(zcl_alarm_AddAlarmTab(APP_ENDPOINT1, code, cluster_id,
	                         app_time_unix_now()) != ZCL_STA_SUCCESS) {
		return 0;
	}
	alarm_count_update();

	alarm.alarmCode = code;
	alarm.clusterId = cluster_id;
	alarm_dst(&dst);
	if(zcl_alarm_alarmCmd(APP_ENDPOINT1, &dst, TRUE, &alarm) != ZCL_STA_SUCCESS) {
		zcl_alarmTable_t *e = alarm_find(code, cluster_id);
		if(e) {
			zcl_alarm_clearAlarmEntry(e);
		}
		alarm_count_update();
		return 0;
	}
	return 1;
}

static void alarm_clear_code(u8 code, u16 cluster_id) {
	zcl_alarmTable_t *e = alarm_find(code, cluster_id);

	if(e) {
		zcl_alarm_clearAlarmEntry(e);
		alarm_count_update();
	}
}

static void alarm_sync_code(u8 code, u16 cluster_id, u16 old_on, u16 new_on) {
	if(new_on && !old_on) {
		alarm_ensure(code, cluster_id);
	}
	else if(!new_on && old_on) {
		alarm_clear_code(code, cluster_id);
	}
}

/* ZCL Alarms mapping for local faults. All of them belong to the Thermostat   */
/* cluster (0x0201); the codes are vendor-specific (>= 0x80) so they never     */
/* collide with the thermostat's standard 0x00/0x01/0x02 alarm codes.          */
static u8 alarm_ensure_mask(u16 mask) {
	u8 changed = 0;

	if(mask & FAULT_E0) changed |= alarm_ensure(0x80, 0x0201);
	if(mask & FAULT_E1) changed |= alarm_ensure(0x81, 0x0201);
	if(mask & FAULT_E2) changed |= alarm_ensure(0x82, 0x0201);
	if(mask & FAULT_E3) changed |= alarm_ensure(0x83, 0x0201);
	if(mask & FAULT_E4) changed |= alarm_ensure(0x84, 0x0201);
	if(mask & FAULT_E5) changed |= alarm_ensure(0x85, 0x0201);
	if(mask & FAULT_E6) changed |= alarm_ensure(0x86, 0x0201);
	if(mask & FAULT_IN_HI)  changed |= alarm_ensure(0x90, 0x0201);
	if(mask & FAULT_IN_LO)  changed |= alarm_ensure(0x91, 0x0201);
	if(mask & FAULT_EXT_HI) changed |= alarm_ensure(0x92, 0x0201);
	if(mask & FAULT_EXT_LO) changed |= alarm_ensure(0x93, 0x0201);
	return changed;
}

/*********************************************************************
 * @fn      App_Fault_ResetAlarm
 *
 * @brief   ResetAlarm (mandatory): drop the matching record from the alarm
 *          table. The fault state itself lives in the CA51F2 mask, so an
 *          alarm whose condition is still active is re-added by the next
 *          alarm_ensure_mask() pass with a fresh Alarm - which is exactly
 *          what the specification requires of a still-active condition.
 *
 * @param   endpoint    - endpoint the command was addressed to
 * @param   code        - alarmCode from the command payload
 * @param   cluster_id  - clusterId from the command payload
 *
 * @return  None
 */
void App_Fault_ResetAlarm(u8 endpoint, u8 code, u16 cluster_id) {
	zcl_alarmTable_t *e = zcl_alarm_findAlarmTab(endpoint, code, cluster_id);

	if(e) {
		zcl_alarm_clearAlarmEntry(e);
		alarm_count_update();
	}
}

/*********************************************************************
 * @fn      App_Fault_ResetAll
 *
 * @brief   ResetAllAlarms (mandatory): same, for the whole table on the
 *          endpoint. Active faults come back on the next mask pass.
 *
 * @param   endpoint - endpoint the command was addressed to
 *
 * @return  None
 */
void App_Fault_ResetAll(u8 endpoint) {
	zcl_alarm_removeAllAlarmEntries(endpoint);
	alarm_count_update();
}

void App_Fault_Init(void) {
	app_fault_mask = 0;
	zcl_attr_alarmCount = 0;
	alarm_snapshot_state = ALARM_SNAP_IDLE;
	alarm_sync_seen = 0;
	alarm_snapshot_ref = 0;
	alarm_snapshot_period_us = 0;
	alarm_ensure_ref = 0;
	zcl_alarm_alarmTabClear();
}

static void alarm_announce_active(void) {
	epInfo_t dst;
	alarm_t alarm;

	alarm_dst(&dst);
	for(u8 i = 0; i < ZCL_ALARM_TABLE_NUM; i++) {
		zcl_alarmTable_t *e = &g_zcl_alarmTab[i];
		if(e->used && e->endpoint == APP_ENDPOINT1) {
			alarm.alarmCode = e->alarm.alarmCode;
			alarm.clusterId = e->alarm.clusterId;
			zcl_alarm_alarmCmd(APP_ENDPOINT1, &dst, TRUE, &alarm);
		}
	}
}

static void alarm_snapshot_send(void) {
	alarm_announce_active();
	alarm_count_update();
	alarm_count_report();
}

void App_Link_FaultSet(uint16_t mask) {
	u16 old = app_fault_mask;
	u8 first = alarm_sync_seen ? 0 : 1;

	if(mask == old && !first) {
		return;
	}
	alarm_sync_seen = 1;

	if(mask != old) {
		alarm_sync_code(0x80, 0x0201, (u16)(old & FAULT_E0), (u16)(mask & FAULT_E0));
		alarm_sync_code(0x81, 0x0201, (u16)(old & FAULT_E1), (u16)(mask & FAULT_E1));
		alarm_sync_code(0x82, 0x0201, (u16)(old & FAULT_E2), (u16)(mask & FAULT_E2));
		alarm_sync_code(0x83, 0x0201, (u16)(old & FAULT_E3), (u16)(mask & FAULT_E3));
		alarm_sync_code(0x84, 0x0201, (u16)(old & FAULT_E4), (u16)(mask & FAULT_E4));
		alarm_sync_code(0x85, 0x0201, (u16)(old & FAULT_E5), (u16)(mask & FAULT_E5));
		alarm_sync_code(0x86, 0x0201, (u16)(old & FAULT_E6), (u16)(mask & FAULT_E6));
		alarm_sync_code(0x90, 0x0201,
		                (u16)(old & FAULT_IN_HI),
		                (u16)(mask & FAULT_IN_HI));
		alarm_sync_code(0x91, 0x0201,
		                (u16)(old & FAULT_IN_LO),
		                (u16)(mask & FAULT_IN_LO));
		alarm_sync_code(0x92, 0x0201,
		                (u16)(old & FAULT_EXT_HI),
		                (u16)(mask & FAULT_EXT_HI));
		alarm_sync_code(0x93, 0x0201,
		                (u16)(old & FAULT_EXT_LO),
		                (u16)(mask & FAULT_EXT_LO));
		app_fault_mask = (u16)mask;
	}

	alarm_snapshot_send();
	alarm_snapshot_ref = (u32)clock_time();
	alarm_snapshot_period_us = ALARM_RETRY_15S_US;
	alarm_snapshot_state = ALARM_SNAP_RETRY15;
}

void App_Fault_Tick(void) {
	u8 changed = 0;
	u32 now = (u32)clock_time();

	/* Reconcile the table at most once per second. alarm_ensure_mask() walks
	   every code and re-sends whatever the coordinator has not got; called on
	   each main-loop pass it would turn a single failed send into a send
	   attempt per iteration, because alarm_ensure() has no backoff. One pass
	   per second is plenty for restoring an entry consumed by GetAlarm.       */
	if(clock_time_exceed(alarm_ensure_ref, ALARM_ENSURE_PERIOD_US)) {
		alarm_ensure_ref = now;
		changed = alarm_ensure_mask(app_fault_mask);
	}

	if(changed) {
		alarm_snapshot_send();
		alarm_snapshot_ref = now;
		alarm_snapshot_period_us = ALARM_RETRY_15S_US;
		alarm_snapshot_state = ALARM_SNAP_RETRY15;
		return;
	}

	if(alarm_snapshot_state == ALARM_SNAP_IDLE) {
		return;
	}
	if(!clock_time_exceed(alarm_snapshot_ref, alarm_snapshot_period_us)) {
		return;
	}

	alarm_snapshot_send();
	now = (u32)clock_time();

	if(alarm_snapshot_state == ALARM_SNAP_RETRY15) {
		alarm_snapshot_ref = now;
		alarm_snapshot_period_us = ALARM_RETRY_60S_US;
		alarm_snapshot_state = zcl_attr_alarmCount ? ALARM_SNAP_PERIODIC : ALARM_SNAP_FINAL;
	}
	else if(alarm_snapshot_state == ALARM_SNAP_PERIODIC) {
		if(zcl_attr_alarmCount) {
			alarm_snapshot_ref = now;
			alarm_snapshot_period_us = ALARM_RETRY_60S_US;
		}
		else {
			alarm_snapshot_state = ALARM_SNAP_IDLE;
		}
	}
	else {
		alarm_snapshot_state = ALARM_SNAP_IDLE;
	}
}
