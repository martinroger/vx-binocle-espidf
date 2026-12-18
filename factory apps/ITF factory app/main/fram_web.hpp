/**
 * @file fram_web.hpp
 * @brief FRAM access for the ITF factory app on v0.4 boards: contents view, and odometer edits kept in step with NVS.
 *
 * The interface board app keeps the odometer in the FRAM and uses NVS as a 1 km backup, and at boot it takes the FRAM
 * record unless NVS is ahead. So every odometer or trip edit made here writes both, and the NVS wipe also erases
 * the FRAM record.
 *
 * Endpoint: GET /api/fram ->
 *   {"supported":bool,"present":bool,"size":2048,"active":-1|0|1,
 *    "slots":[{"addr":0,"valid":bool,"seq":n,"odometer_m":n,"trip_m":n,"pending_pulses":n}, ...],
 *    "hex":"<2048 bytes as hex>"}
 * On boards without a FRAM, only "supported":false is returned.
 */

#pragma once

#include <cstdio>
#include <cstdlib>
#include "esp_http_server.h"
#include "esp_log.h"
#include "hw_revision.hpp"

#if CONFIG_HW_HAS_FRAM

#include "fram_fm24cl16b.hpp"

namespace fram_web
{
	inline vx::fram::Fm24cl16b chip;
	inline vx::fram::Fm24OdoSlots slots{chip};
	inline bool present = false;

	/** Describe and probe the chip. Call after i2cdev_init(). */
	inline void init()
	{
		present = chip.init((i2c_port_t)0, (gpio_num_t)CONFIG_SDA_PIN, (gpio_num_t)CONFIG_SCL_PIN) == ESP_OK && chip.isPresent();
		ESP_LOGI("FRAM", "FM24CL16B %s", present ? "found" : "not found");
	}

	/**
	 * Read the current FRAM record. @p valid is false when neither slot holds one.
	 * @return ESP_ERR_NOT_FOUND when the chip is missing, or the bus error.
	 */
	inline esp_err_t current(vx::fram::OdoRecord &rec, bool &valid)
	{
		if (!present)
			return ESP_ERR_NOT_FOUND;
		vx::fram::SlotScan scan;
		esp_err_t err = slots.scan(scan);
		if (err != ESP_OK)
			return err;
		const int n = scan.newest();
		valid = n >= 0;
		if (valid)
			rec = scan.rec[n];
		return ESP_OK;
	}
}

/** Odometer and trip as the interface board will see them: the FRAM record unless NVS is ahead. */
inline void fram_merge_odo(uint32_t &odometer_m, uint32_t &trip_m, bool &from_fram)
{
	vx::fram::OdoRecord rec;
	bool valid = false;
	from_fram = false;
	if (fram_web::current(rec, valid) == ESP_OK)
	{
		const vx::fram::BootChoice c = vx::fram::chooseAtBoot(valid, rec, odometer_m, trip_m);
		odometer_m = c.value.odometerM;
		trip_m = c.value.tripM;
		from_fram = c.fromFram;
	}
}

/** Write odometer and trip (as already stored in NVS) to the FRAM as a new record, pending pulses cleared. */
inline esp_err_t fram_store_odo(uint32_t odometer_m, uint32_t trip_m)
{
	vx::fram::OdoRecord rec;
	bool valid = false;
	esp_err_t err = fram_web::current(rec, valid); // positions the slot rotation after the current record
	if (err != ESP_OK)
		return err;
	rec.odometerM = odometer_m;
	rec.tripM = trip_m;
	rec.pendingPulses = 0;
	return fram_web::slots.save(rec);
}

/** Erase both odometer slots (used by the NVS wipe). */
inline esp_err_t fram_erase_odo()
{
	return fram_web::present ? fram_web::slots.erase() : ESP_ERR_NOT_FOUND;
}

static esp_err_t fram_get_handler(httpd_req_t *req)
{
	using namespace vx::fram;
	httpd_resp_set_type(req, "application/json");
	if (!fram_web::present)
		fram_web::init(); // retry, e.g. after reseating a board
	if (!fram_web::present)
		return httpd_resp_sendstr(req, "{\"supported\":true,\"present\":false}");

	uint8_t *mem = (uint8_t *)malloc(SIZE_BYTES);
	char *out = (char *)malloc(SIZE_BYTES * 2 + 512);
	esp_err_t err = (mem && out) ? fram_web::chip.read(0, mem, SIZE_BYTES) : ESP_ERR_NO_MEM;
	if (err != ESP_OK)
	{
		free(mem);
		free(out);
		return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, esp_err_to_name(err));
	}
	SlotScan scan;
	for (int s = 0; s < 2; ++s)
	{
		uint8_t raw[RECORD_SIZE];
		memcpy(raw, mem + SLOT_ADDR[s], RECORD_SIZE);
		scan.valid[s] = decode(raw, scan.rec[s]);
	}
	int n = snprintf(out, 512, "{\"supported\":true,\"present\":true,\"size\":%u,\"active\":%d,\"slots\":[", SIZE_BYTES, scan.newest());
	for (int s = 0; s < 2; ++s)
		n += snprintf(out + n, 512 - n, "%s{\"addr\":%u,\"valid\":%s,\"seq\":%lu,\"odometer_m\":%lu,\"trip_m\":%lu,\"pending_pulses\":%lu}",
					  s ? "," : "", SLOT_ADDR[s], scan.valid[s] ? "true" : "false", (unsigned long)scan.rec[s].seq,
					  (unsigned long)scan.rec[s].odometerM, (unsigned long)scan.rec[s].tripM, (unsigned long)scan.rec[s].pendingPulses);
	n += snprintf(out + n, 512 - n, "],\"hex\":\"");
	static const char hexDigits[] = "0123456789abcdef";
	for (int i = 0; i < SIZE_BYTES; ++i)
	{
		out[n++] = hexDigits[mem[i] >> 4];
		out[n++] = hexDigits[mem[i] & 0xF];
	}
	strcpy(out + n, "\"}");
	err = httpd_resp_sendstr(req, out);
	free(mem);
	free(out);
	return err;
}

#else // no FRAM on this hardware revision

inline void fram_merge_odo(uint32_t &, uint32_t &, bool &from_fram) { from_fram = false; }
inline esp_err_t fram_store_odo(uint32_t, uint32_t) { return ESP_OK; }
inline esp_err_t fram_erase_odo() { return ESP_ERR_NOT_SUPPORTED; }

static esp_err_t fram_get_handler(httpd_req_t *req)
{
	httpd_resp_set_type(req, "application/json");
	return httpd_resp_sendstr(req, "{\"supported\":false}");
}

#endif
