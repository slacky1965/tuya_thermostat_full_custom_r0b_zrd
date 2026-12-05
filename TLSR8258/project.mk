# Add inputs and outputs from these tool invocations to the build variables
OUT_DIR += \
/$(SRC_PATH) \
/$(SRC_PATH)/zcl \
/$(SRC_PATH)/common
 
OBJS += \
$(OUT_PATH)/$(SRC_PATH)/common/main.o \
$(OUT_PATH)/$(SRC_PATH)/common/flash.o \
$(OUT_PATH)/$(SRC_PATH)/zcl/zcl_thermostat_ui_cfg.o \
$(OUT_PATH)/$(SRC_PATH)/zcl/zcl_app_thermostat.o \
$(OUT_PATH)/$(SRC_PATH)/zcl/zcl_app_fancontrol.o \
$(OUT_PATH)/$(SRC_PATH)/zcl/zcl_relative_humidity_measurement.o \
$(OUT_PATH)/$(SRC_PATH)/zcl/zcl_reporting.o \
$(OUT_PATH)/$(SRC_PATH)/zcl/zcl_alarm.o \
$(OUT_PATH)/$(SRC_PATH)/app_fault.o \
$(OUT_PATH)/$(SRC_PATH)/app_endpoint_cfg.o \
$(OUT_PATH)/$(SRC_PATH)/app_utility.o \
$(OUT_PATH)/$(SRC_PATH)/app_time.o \
$(OUT_PATH)/$(SRC_PATH)/app_uart.o \
$(OUT_PATH)/$(SRC_PATH)/app_link.o \
$(OUT_PATH)/$(SRC_PATH)/app_ota.o \
$(OUT_PATH)/$(SRC_PATH)/app_thermostat.o \
$(OUT_PATH)/$(SRC_PATH)/app_main.o \
$(OUT_PATH)/$(SRC_PATH)/zb_appCb.o \
$(OUT_PATH)/$(SRC_PATH)/zcl_appCb.o

#$(OUT_PATH)/$(SRC_PATH)/app_button.o \
#$(OUT_PATH)/$(SRC_PATH)/app_light.o \
#$(OUT_PATH)/$(SRC_PATH)/app_reporting.o \

# Alarms cluster (0x0009): app-local zcl/zcl_alarm.c replaces the SDK object -
# the SDK file does not compile under ZCL_ALARMS ("buf[8];" without a type in
# getAlarmRsp, undeclared "endpoint" in getAlarmPrc), and its GetAlarm handler
# is declined there (optional command). app_fault.c mirrors the CA51 fault mask
# into the alarm table and drives Alarm/AlarmCount; SDK objects are excluded in
# make/zcl.mk. Header edits (app_cfg.h/stack_cfg.h) need "make -C TLSR8258
# clean" - project.mk has no header dependencies.


# Each subdirectory must supply rules for building sources it contributes
$(OUT_PATH)/$(SRC_PATH)/%.o: $(SRC_PATH)/%.c 
	@echo 'Building file: $<'
	@$(CC) $(GCC_FLAGS) $(INCLUDE_PATHS) -c -o"$@" "$<"


