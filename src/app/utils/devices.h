#pragma once

#include <stdint.h>

#include "app/utils/pinout.h"
#include "devices/adc.h"
#include "devices/actuator.h"
#include "devices/barometer.h"
#include "devices/gnss.h"
#include "devices/imu.h"
#include "devices/magnetometer.h"
#include "devices/radio.h"
#include "devices/temperature.h"
#include "devices/pt.h"
#include "devices/rtd.h"
#include "devices/sg.h"

#define VALVE_COUNT 12U
#define SERVO_COUNT 8U
#define ARRAY_COUNT(a) (sizeof(a) / sizeof((a)[0]))
#define ADC_CHANNEL_CAPACITY (ARRAY_COUNT(selected_pts) + ARRAY_COUNT(selected_rtds) + ARRAY_COUNT(selected_sgs))

static radio_t radio_dev;
static radio_spi_dev radio_spi_config = {
	.spi_inst = (uint8_t)RADIO_SPI_INST,
	.ss_pin = (uint8_t)RADIO_SPI_CS
};

static radio_config_t radio_config = {
	.reset_pin = (uint8_t)RADIO_SHDN,
	.nirq_pin = (uint8_t)RADIO_IRQ,
	.reset_active_high = 0,
	.channel = 0
};

static gnss_t gnss_dev = {
	.spi_config = {
		.spi_inst = (uint8_t)GNSS_SPI_INST,
		.ss_pin = (uint8_t)GNSS_SPI_CS
	},
	.config = {
		.meas_rate_ms = 200,
		.constellation_mask = GNSS_CONSTELLATION_GPS | GNSS_CONSTELLATION_GLONASS | GNSS_CONSTELLATION_BEIDOU,
		.dyn_model = GNSS_DYN_AIRBORNE_4G,
		.power_mode = GNSS_POWER_CONTINUOUS
	},
	.initialized = 0
};

static struct imu_spi_dev imu_dev1 = {
	.inst = (uint8_t)SENSOR_SPI_INST,
	.ss_pin = (uint8_t)IMU_1_CS
};

static struct imu_spi_dev imu_dev2 = {
	.inst = (uint8_t)SENSOR_SPI_INST,
	.ss_pin = (uint8_t)IMU_2_CS
};

static barometer_t barometer_dev1 = {
	.spi_dev = {
		.inst = (uint8_t)SENSOR_SPI_INST,
		.ss_pin = (uint8_t)BARO_1_CS
	},
	.osr = OSR_4096,
	.calibration_data = {0},
	.result = {0}
};

static barometer_t barometer_dev2 = {
	.spi_dev = {
		.inst = (uint8_t)SENSOR_SPI_INST,
		.ss_pin = (uint8_t)BARO_2_CS
	},
	.osr = OSR_4096,
	.calibration_data = {0},
	.result = {0}
};

static struct magnetometer_spi_dev magnetometer_dev1 = {
	.inst = (uint8_t)SENSOR_SPI_INST,
	.ss_pin = (uint8_t)MAGNOTOMETER_CS
};

static struct magnetometer_spi_dev magnetometer_dev2 = {
	.inst = (uint8_t)SENSOR_SPI_INST,
	.ss_pin = (uint8_t)MAGNOTOMETER_CS
};

static temperature_t temperature_dev1 = {
	.spi_config = {
		.spi_inst = (uint8_t)SENSOR_SPI_INST,
		.ss_pin = (uint8_t)POWER_TMP_CS
	},
	.config = {
		.mode = temperature_MODE_CONTINUOUS,
		.resolution = temperature_RES_16_BIT
	}
};

static temperature_t temperature_dev2 = {
	.spi_config = {
		.spi_inst = (uint8_t)SENSOR_SPI_INST,
		.ss_pin = (uint8_t)ANALOG_TMP_CS
	},
	.config = {
		.mode = temperature_MODE_CONTINUOUS,
		.resolution = temperature_RES_16_BIT
	}
};

static struct adc_spi_dev adc_dev1 = {
	.inst = (uint8_t)SENSOR_SPI_INST,
	.ss_pin = (uint8_t)SENSOR_CS_1};

static struct adc_spi_dev adc_dev2 = {
	.inst = (uint8_t)SENSOR_SPI_INST,
	.ss_pin = (uint8_t)SENSOR_CS_2};

static struct adc_spi_dev adc_dev3 = {
	.inst = (uint8_t)SENSOR_SPI_INST,
	.ss_pin = (uint8_t)SENSOR_CS_3};

static struct adc_spi_dev adc_dev4 = {
	.inst = (uint8_t)SENSOR_SPI_INST,
	.ss_pin = (uint8_t)SENSOR_CS_4};

static struct adc_spi_dev adc_dev5 = {
	.inst = (uint8_t)SENSOR_SPI_INST,
	.ss_pin = (uint8_t)SENSOR_CS_5};

static struct adc_spi_dev adc_dev6 = {
	.inst = (uint8_t)SENSOR_SPI_INST,
	.ss_pin = (uint8_t)SENSOR_CS_6
};

// will be obsolete
static const struct adc_channel adc_channels[] = {
	{.pos_pin = AIN5,
	 .neg_pin = AINCOM,
	 .gain = GAIN_1,
	 .source = REF_EXT_1,
	 .ref_uv = 5000000,
	 .name = "U5, AIN5: external ref"},
};

static const uint8_t adc_channel_count = (uint8_t)(sizeof(adc_channels) / sizeof(adc_channels[0]));

static const pt_id selected_pts[] = {
	pt_sig_1, pt_sig_2, pt_sig_3, pt_sig_4, pt_sig_5, pt_sig_6,
	pt_sig_7, pt_sig_8, pt_sig_9, pt_sig_10, pt_sig_13, pt_sig_14,
	pt_sig_15, pt_sig_16, pt_sig_17, pt_sig_18, pt_sig_19, pt_sig_20,
	pt_sig_21, pt_sig_22
};

static const rtd_id selected_rtds[] = {
	RTD_1, RTD_2, RTD_3, RTD_4, RTD_5, RTD_6,
	RTD_7, RTD_8, RTD_9, RTD_10, RTD_11, RTD_12,
	RTD_13, RTD_14, RTD_15, RTD_16, RTD_17, RTD_18,
	RTD_19, RTD_20, RTD_21, RTD_22, RTD_23, RTD_24
};

static const sg_id selected_sgs[] = {
	SG_1, SG_2, SG_3
};

static uint8_t valve_states[VALVE_COUNT];
static uint16_t servo_states[SERVO_COUNT];
