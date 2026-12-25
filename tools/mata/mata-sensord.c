// SPDX-License-Identifier: MIT
/*
 * mata-sensord — Open-source SLPI SSC v1 sensor daemon for Essential Phone PH-1
 *
 * Bridges Qualcomm MSM8998 SLPI (SSC v1) over Linux AF_QIPCRTR to the standard
 * Linux desktop/mobile D-Bus interface (net.hadess.SensorProxy) used by Phosh,
 * gnome-settings-daemon, and monitor-sensor:
 *
 *  1. Serves Qualcomm SNS_REG2_SVC (service 271, v2) over QRTR using the
 *     device's factory read-only /persist/sensors/sns.reg (cached locally at
 *     /var/lib/mata-sensord/sns.reg; /persist is never mounted read-write).
 *  2. Discovers SLPI's SNS_SMGR_SVC (service 256, v1) via QRTR_TYPE_NEW_LOOKUP,
 *     queries SNS_SMGR_ALL_SENSOR_INFO_REQ_V01, and starts/stops periodic
 *     reports on demand when D-Bus clients claim Accelerometer, Ambient Light,
 *     or Proximity sensors.
 *  3. Exposes /net/hadess/SensorProxy (net.hadess.SensorProxy) on the system
 *     D-Bus via sd-bus (libsystemd), tracking per-client claims and cleaning
 *     up automatically on client disconnect (NameOwnerChanged).
 */

#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/qrtr.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#ifndef MATA_SENSORD_UNIT_TEST
#include <systemd/sd-bus.h>
#endif

#ifndef AF_QIPCRTR
#define AF_QIPCRTR 42
#endif

/* QMI wire header (7 bytes, little-endian) */
#define QMI_FLAG_REQ  0x00
#define QMI_FLAG_RESP 0x02
#define QMI_FLAG_IND  0x04

struct qmi_hdr {
	uint8_t  flags;
	uint16_t txn_id;
	uint16_t msg_id;
	uint16_t msg_len;
} __attribute__((packed));

/* Qualcomm SSC v1 QMI service IDs */
#define SNS_SMGR_SVC_ID 256 /* 0x0100 */
#define SNS_REG2_SVC_ID 271 /* 0x010f */

/* SNS_REG2_SVC message IDs */
#define SNS_COMMON_CANCEL_MSG_ID      0x0000
#define SNS_COMMON_VERSION_MSG_ID     0x0001
#define SNS_REG_SINGLE_READ_MSG_ID    0x0002
#define SNS_REG_SINGLE_WRITE_MSG_ID   0x0003
#define SNS_REG_GROUP_READ_MSG_ID     0x0004
#define SNS_REG_GROUP_WRITE_MSG_ID    0x0005

/* SNS_SMGR_SVC message IDs */
#define SNS_SMGR_REPORT_REQ_MSG_ID          0x0002
#define SNS_SMGR_REPORT_IND_MSG_ID          0x0003
#define SNS_SMGR_ALL_SENSOR_INFO_REQ_MSG_ID 0x0005

/* SNS_SMGR Sensor IDs & Data Types */
#define SNS_SMGR_ID_ACCEL_V01      0
#define SNS_SMGR_ID_GYRO_V01       10
#define SNS_SMGR_ID_MAG_V01        20
#define SNS_SMGR_ID_PRESSURE_V01   30
#define SNS_SMGR_ID_PROX_LIGHT_V01 40

#define SNS_SMGR_DATA_TYPE_PRIMARY_V01   0
#define SNS_SMGR_DATA_TYPE_SECONDARY_V01 1

#define SNS_SMGR_REPORT_ACTION_ADD_V01    1
#define SNS_SMGR_REPORT_ACTION_DELETE_V01 2

#define REPORT_ID_ACCEL 1
#define REPORT_ID_LIGHT 2
#define REPORT_ID_PROX  3

#define SNS_REG_CACHE_DIR  "/var/lib/mata-sensord"
#define SNS_REG_CACHE_PATH "/var/lib/mata-sensord/sns.reg"
#define PERSIST_DEV_PATH   "/dev/disk/by-partlabel/persist"
#define PERSIST_MNT_PATH   "/run/mata-sensord-persist"
#define SNS_REG_MAX_SIZE   65536

/*
 * MSM8998 SSC v1 sns.reg group table (group_id -> size, byte offset).
 * Total file size: 25468 bytes (100 groups).
 */
struct sns_reg_group {
	uint16_t group_id;
	uint16_t size;
	uint16_t offset;
};

static const struct sns_reg_group sns_reg_groups[] = {
	{     0,  24,     0 }, {  1040, 128,   256 }, {  2000,  16,   512 },
	{  2001,  12,   768 }, {  2002,  24,  1024 }, {  2500,  21,  1280 },
	{  2600, 234,  1536 }, {  2610,  24,  1792 }, {    10,  24,  2048 },
	{    50,   5,  2304 }, {  1000,   3,  2560 }, {  1001,   3,  2816 },
	{  1010,   3,  3072 }, {  1020,   3,  3328 }, {  2620,  36,  3584 },
	{  2630,  24,  3840 }, {  2640,  10,  4096 }, {  2050,  12,  4352 },
	{  2650, 172,  4608 }, { 65535,  52,  4864 }, {  2660,   5,  5120 },
	{  2670,  16,  5376 }, {  2680,  13,  5632 }, {  2690, 256,  5888 },
	{  2692, 256,  6144 }, {  2693, 256,  6400 }, {  2694, 256,  6656 },
	{  2695, 256,  6912 }, {  2696, 256,  7168 }, {  2700, 224,  7424 },
	{  2701, 224,  7680 }, {  2800,  34,  7936 }, {  2900,   4,  8192 },
	{  2910,   4,  8448 }, {  2920,   4,  8704 }, {  2930,   4,  8960 },
	{  2940,  36,  9216 }, {  2950,   8,  9472 }, {  2691, 256,  9728 },
	{  2698, 256,  9984 }, {  2960,   4, 10240 }, {  2970, 143, 10496 },
	{  2980, 126, 10752 }, {  2971,  22, 11008 }, {  2990,  32, 11264 },
	{  2699, 256, 11520 }, {  3000, 256, 11776 }, {  2697, 256, 12032 },
	{    20, 126, 12288 }, {  3010, 256, 12544 }, {  1050, 256, 12800 },
	{  1090, 256, 13056 }, {  1091, 256, 13312 }, {  3020, 256, 13568 },
	{  1080, 128, 13824 }, {  1081, 128, 14080 }, {  1110,   3, 14336 },
	{  3050, 256, 14592 }, {  3040,  20, 14848 }, {  3060, 256, 15104 },
	{  3070,  12, 15360 }, {  1120,  24, 15616 }, {  1130,  24, 15872 },
	{  3080,  90, 16128 }, {  1140,  24, 16384 }, {  1030,  24, 16640 },
	{  3300,  14, 16896 }, {  3301,  14, 17152 }, {  3302,  14, 17408 },
	{  3303,  14, 17664 }, {  3304,  14, 17920 }, {  3305,  14, 18176 },
	{  3306,  14, 18432 }, {  3307,  14, 18688 }, {  3308,  14, 18944 },
	{  3309,  14, 19200 }, {  3310,  14, 19456 }, {  3311,  14, 19712 },
	{  3312,  14, 19968 }, {  3313,  14, 20224 }, {  3314,  14, 20480 },
	{  3315,  14, 20736 }, {  3316,  14, 20992 }, {  3317,  14, 21248 },
	{  3318,  14, 21504 }, {  3319,  14, 21760 }, {  3320,  14, 22016 },
	{  3321,  14, 22272 }, {  3322,  14, 22528 }, {  3323,  14, 22784 },
	{  3324,  14, 23040 }, {  3325,  14, 23296 }, {  3326,  14, 23552 },
	{  3327,  14, 23808 }, {  3328,  14, 24064 }, {  3329,  14, 24320 },
	{  3090,  20, 24576 }, {  3400,  28, 24832 }, {  3330, 233, 25088 },
	{  3331, 124, 25344 },
};
#define NUM_SNS_REG_GROUPS (sizeof(sns_reg_groups) / sizeof(sns_reg_groups[0]))

static const struct sns_reg_group *find_reg_group(uint16_t group_id)
{
	for (size_t i = 0; i < NUM_SNS_REG_GROUPS; i++) {
		if (sns_reg_groups[i].group_id == group_id)
			return &sns_reg_groups[i];
	}
	return NULL;
}

/* Global daemon state */
#define MAX_CLAIMANTS 32

struct claim_list {
	char *senders[MAX_CLAIMANTS];
	int count;
};

struct daemon_state {
	uint8_t reg_buf[SNS_REG_MAX_SIZE];
	size_t  reg_size;

	int reg_fd;
	int smgr_fd;

	bool     smgr_up;
	uint32_t smgr_node;
	uint32_t smgr_port;
	uint16_t next_txn_id;

	bool has_accel;
	bool has_light;
	bool has_prox;

	bool accel_streaming;
	bool light_streaming;
	bool prox_streaming;

	const char *orientation;
	const char *tilt;
	double      light_lux;
	bool        prox_near;

	struct claim_list accel_claims;
	struct claim_list light_claims;
	struct claim_list prox_claims;

	bool debug;
#ifndef MATA_SENSORD_UNIT_TEST
	sd_bus *bus;
#endif
};

#ifndef MATA_SENSORD_UNIT_TEST
static volatile sig_atomic_t g_quit = 0;

static void handle_sig(int sig)
{
	(void)sig;
	g_quit = 1;
}
#endif

/* ---------- Little-endian & QMI TLV helpers ---------- */

static inline uint16_t get_le16(const uint8_t *p)
{
	return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static inline uint32_t get_le32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
	       ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline void put_le16(uint8_t *p, uint16_t v)
{
	p[0] = (uint8_t)(v & 0xff);
	p[1] = (uint8_t)((v >> 8) & 0xff);
}

static inline void put_le32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)(v & 0xff);
	p[1] = (uint8_t)((v >> 8) & 0xff);
	p[2] = (uint8_t)((v >> 16) & 0xff);
	p[3] = (uint8_t)((v >> 24) & 0xff);
}

static size_t tlv_append(uint8_t *buf, size_t off, uint8_t tag,
			 const void *val, uint16_t len)
{
	buf[off] = tag;
	put_le16(buf + off + 1, len);
	if (len > 0 && val)
		memcpy(buf + off + 3, val, len);
	return off + 3 + len;
}

static const uint8_t *tlv_find(const uint8_t *payload, size_t payload_len,
			       uint8_t tag, uint16_t *out_len)
{
	size_t off = 0;
	while (off + 3 <= payload_len) {
		uint8_t t = payload[off];
		uint16_t l = get_le16(payload + off + 1);
		if (off + 3 + l > payload_len)
			break;
		if (t == tag) {
			if (out_len)
				*out_len = l;
			return payload + off + 3;
		}
		off += 3 + l;
	}
	return NULL;
}

/* ---------- Orientation & Tilt state machine ---------- */

/*
 * Standard Android sensor frame (after SAE->Android mapping):
 *   +X: right, +Y: up, +Z: out of screen (towards user)
 *   Portrait upright ("normal"):      (0, +9.81, 0)
 *   Upside-down ("bottom-up"):        (0, -9.81, 0)
 *   Rotated 90° CCW ("left-up"):      (+9.81, 0, 0)
 *   Rotated 90° CW ("right-up"):      (-9.81, 0, 0)
 *   Flat face-up:                     (0, 0, +9.81)
 *
 * Uses iio-sensor-proxy style hysteresis: requires a clear dominant axis
 * (angle within ~30° of cardinal and not nearly flat on Z) to switch.
 */
static const char *compute_orientation(double x, double y, double z,
				       const char *current)
{
	double mag = sqrt(x * x + y * y + z * z);
	if (mag < 2.0)
		return current;

	/* Ignore orientation changes when device is nearly flat (|z| > 0.85 g) */
	if (fabs(z) / mag > 0.85)
		return (strcmp(current, "undefined") == 0) ? "normal" : current;

	double ax = fabs(x);
	double ay = fabs(y);

	/* Hysteresis: require dominant axis to exceed other axis by 1.35x */
	if (ay > ax * 1.35) {
		return (y >= 0.0) ? "normal" : "bottom-up";
	} else if (ax > ay * 1.35) {
		return (x >= 0.0) ? "left-up" : "right-up";
	}
	return current;
}

static const char *compute_tilt(double x, double y, double z)
{
	double mag = sqrt(x * x + y * y + z * z);
	if (mag < 2.0)
		return "undefined";

	double zn = z / mag;
	if (zn > 0.85)
		return "face-up";
	if (zn < -0.85)
		return "face-down";
	if (zn > 0.35)
		return "tilted-up";
	if (zn < -0.35)
		return "tilted-down";
	return "vertical";
}

/* ---------- Read-only sns.reg loader ---------- */

static int copy_file_ro(const char *src, const char *dst)
{
	int in = open(src, O_RDONLY);
	if (in < 0)
		return -1;

	char tmp[256];
	snprintf(tmp, sizeof(tmp), "%s.tmp", dst);
	int out = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (out < 0) {
		close(in);
		return -1;
	}

	uint8_t buf[4096];
	ssize_t n;
	int ret = 0;
	while ((n = read(in, buf, sizeof(buf))) > 0) {
		if (write(out, buf, (size_t)n) != n) {
			ret = -1;
			break;
		}
	}
	if (n < 0)
		ret = -1;

	close(in);
	close(out);
	if (ret == 0) {
		if (rename(tmp, dst) < 0)
			ret = -1;
	} else {
		unlink(tmp);
	}
	return ret;
}

static int ensure_sns_reg_loaded(struct daemon_state *st, const char *path)
{
	struct stat sb;
	if (stat(path, &sb) != 0 || sb.st_size < 1024) {
		/* Extract factory sns.reg read-only from /persist */
		mkdir(SNS_REG_CACHE_DIR, 0755);
		mkdir(PERSIST_MNT_PATH, 0700);
		if (mount(PERSIST_DEV_PATH, PERSIST_MNT_PATH, "ext4",
			  MS_RDONLY | MS_NOSUID | MS_NODEV | MS_NOEXEC, NULL) == 0) {
			char src[256];
			snprintf(src, sizeof(src), "%s/sensors/sns.reg", PERSIST_MNT_PATH);
			if (copy_file_ro(src, path) == 0) {
				fprintf(stderr, "mata-sensord: cached factory sns.reg (ro) -> %s\n", path);
			} else {
				fprintf(stderr, "mata-sensord: failed to copy %s: %s\n",
					src, strerror(errno));
			}
			umount(PERSIST_MNT_PATH);
		} else {
			fprintf(stderr, "mata-sensord: mount %s (ro) failed: %s\n",
				PERSIST_DEV_PATH, strerror(errno));
		}
		rmdir(PERSIST_MNT_PATH);
	}

	int fd = open(path, O_RDONLY);
	if (fd < 0) {
		fprintf(stderr, "mata-sensord: cannot open %s: %s\n", path, strerror(errno));
		return -1;
	}
	ssize_t n = read(fd, st->reg_buf, sizeof(st->reg_buf));
	close(fd);
	if (n <= 0) {
		fprintf(stderr, "mata-sensord: empty sns.reg at %s\n", path);
		return -1;
	}
	st->reg_size = (size_t)n;
	fprintf(stderr, "mata-sensord: loaded sns.reg (%zu bytes)\n", st->reg_size);
	return 0;
}

/* ---------- SNS_REG2 QMI Server ---------- */

static size_t handle_sns_reg2_packet(struct daemon_state *st,
				     const uint8_t *req, size_t req_len,
				     uint8_t *resp, size_t resp_cap)
{
	if (req_len < sizeof(struct qmi_hdr) || resp_cap < 512)
		return 0;

	const struct qmi_hdr *rh = (const struct qmi_hdr *)req;
	if (rh->flags != QMI_FLAG_REQ)
		return 0;

	const uint8_t *payload = req + sizeof(struct qmi_hdr);
	size_t payload_len = req_len - sizeof(struct qmi_hdr);
	if (payload_len > rh->msg_len)
		payload_len = rh->msg_len;

	uint8_t *body = resp + sizeof(struct qmi_hdr);
	size_t off = 0;

	switch (rh->msg_id) {
	case SNS_COMMON_CANCEL_MSG_ID: {
		if (st->debug)
			fprintf(stderr, "mata-sensord: REG2 CANCEL txn=%u\n", rh->txn_id);
		uint8_t common[2] = { 0, 0 };
		off = tlv_append(body, off, 0x02, common, 2);
		break;
	}
	case SNS_COMMON_VERSION_MSG_ID: {
		if (st->debug)
			fprintf(stderr, "mata-sensord: REG2 VERSION txn=%u\n", rh->txn_id);
		uint8_t common[2] = { 0, 0 };
		uint8_t ver[4];
		uint8_t max_id[2];
		put_le32(ver, 2);
		put_le16(max_id, 6);
		off = tlv_append(body, off, 0x02, common, 2);
		off = tlv_append(body, off, 0x03, ver, 4);
		off = tlv_append(body, off, 0x04, max_id, 2);
		break;
	}
	case SNS_REG_GROUP_READ_MSG_ID: {
		uint16_t glen = 0;
		const uint8_t *gptr = tlv_find(payload, payload_len, 0x01, &glen);
		uint16_t gid = (gptr && glen >= 2) ? get_le16(gptr) : 0xffff;
		const struct sns_reg_group *grp = find_reg_group(gid);

		if (grp && (size_t)grp->offset + grp->size <= st->reg_size) {
			uint8_t common[2] = { 0, 0 };
			uint8_t gid_le[2];
			uint8_t data_tlv[2 + 256];
			put_le16(gid_le, gid);
			put_le16(data_tlv, grp->size);
			memcpy(data_tlv + 2, st->reg_buf + grp->offset, grp->size);

			off = tlv_append(body, off, 0x02, common, 2);
			off = tlv_append(body, off, 0x03, gid_le, 2);
			off = tlv_append(body, off, 0x04, data_tlv, (uint16_t)(2 + grp->size));
			if (st->debug)
				fprintf(stderr, "mata-sensord: REG2 GROUP_READ gid=%u (%u B)\n",
					gid, grp->size);
		} else {
			/* Return SNS_RESULT_FAILURE_V01 (1), SENSOR1_EBAD_PARAM (7) */
			uint8_t common[2] = { 1, 7 };
			uint8_t gid_le[2];
			uint8_t empty[2] = { 0, 0 };
			put_le16(gid_le, gid);
			off = tlv_append(body, off, 0x02, common, 2);
			off = tlv_append(body, off, 0x03, gid_le, 2);
			off = tlv_append(body, off, 0x04, empty, 2);
			fprintf(stderr, "mata-sensord: REG2 GROUP_READ unknown gid=%u\n", gid);
		}
		break;
	}
	case SNS_REG_GROUP_WRITE_MSG_ID: {
		/* Update in-memory copy only; never write back to /persist */
		uint16_t glen = 0, dlen = 0;
		const uint8_t *gptr = tlv_find(payload, payload_len, 0x01, &glen);
		const uint8_t *dptr = tlv_find(payload, payload_len, 0x02, &dlen);
		if (st->debug)
			fprintf(stderr, "mata-sensord: REG2 GROUP_WRITE gid=%u dlen=%u\n",
				(gptr && glen >= 2) ? get_le16(gptr) : 0xffff, dlen);
		if (gptr && glen >= 2 && dptr && dlen >= 2) {
			uint16_t gid = get_le16(gptr);
			uint16_t n = get_le16(dptr);
			const struct sns_reg_group *grp = find_reg_group(gid);
			if (grp && n <= grp->size && (size_t)2 + n <= dlen &&
			    (size_t)grp->offset + n <= st->reg_size) {
				memcpy(st->reg_buf + grp->offset, dptr + 2, n);
			}
		}
		uint8_t common[2] = { 0, 0 };
		off = tlv_append(body, off, 0x02, common, 2);
		break;
	}
	case SNS_REG_SINGLE_WRITE_MSG_ID: {
		if (st->debug)
			fprintf(stderr, "mata-sensord: REG2 SINGLE_WRITE txn=%u\n", rh->txn_id);
		uint8_t common[2] = { 0, 0 };
		off = tlv_append(body, off, 0x02, common, 2);
		break;
	}
	default: {
		uint8_t common[2] = { 1, 5 }; /* SNS_RESULT_FAILURE, EBAD_MSG_ID */
		off = tlv_append(body, off, 0x02, common, 2);
		fprintf(stderr, "mata-sensord: REG2 unhandled msg_id=0x%04x\n", rh->msg_id);
		break;
	}
	}

	struct qmi_hdr *wh = (struct qmi_hdr *)resp;
	wh->flags   = QMI_FLAG_RESP;
	wh->txn_id  = rh->txn_id;
	wh->msg_id  = rh->msg_id;
	wh->msg_len = (uint16_t)off;
	return sizeof(struct qmi_hdr) + off;
}

/* ---------- SNS_SMGR QMI Client ---------- */

static size_t build_smgr_all_sensor_info_req(uint16_t txn_id, uint8_t *buf)
{
	struct qmi_hdr *h = (struct qmi_hdr *)buf;
	h->flags   = QMI_FLAG_REQ;
	h->txn_id  = txn_id;
	h->msg_id  = SNS_SMGR_ALL_SENSOR_INFO_REQ_MSG_ID;
	h->msg_len = 0;
	return sizeof(struct qmi_hdr);
}

static size_t build_smgr_report_req(uint16_t txn_id, uint8_t report_id,
				    uint8_t action, uint16_t rate_hz,
				    uint8_t sensor_id, uint8_t data_type,
				    uint8_t *buf)
{
	uint8_t *body = buf + sizeof(struct qmi_hdr);
	size_t off = 0;

	uint8_t rate_le[2];
	put_le16(rate_le, rate_hz);
	uint8_t buf_factor = 1;

	/*
	 * TLV 0x05: var-len array (1-byte count) of sns_smgr_periodic_report_item_s_v01
	 * Wire format (packed, 19 bytes per item):
	 *   u8 SensorId, u8 DataType, u8 Sensitivity, u8 Decimation,
	 *   u16 MinSampleRate, u8 StationaryOption, u8 DoThresholdTest,
	 *   u8 ThresholdOutsideMinMax, u8 ThresholdDelta, u8 ThresholdAllAxes,
	 *   u32 ThresholdMinMax[2]
	 */
	uint8_t item_tlv[1 + 19];
	memset(item_tlv, 0, sizeof(item_tlv));
	item_tlv[0] = 1;           /* Item_len = 1 */
	item_tlv[1] = sensor_id;   /* SensorId */
	item_tlv[2] = data_type;   /* DataType */
	item_tlv[3] = 0;           /* Sensitivity */
	item_tlv[4] = 1;           /* Decimation = RECENT_SAMPLE */

	off = tlv_append(body, off, 0x01, &report_id, 1);
	off = tlv_append(body, off, 0x02, &action, 1);
	off = tlv_append(body, off, 0x03, rate_le, 2);
	off = tlv_append(body, off, 0x04, &buf_factor, 1);
	off = tlv_append(body, off, 0x05, item_tlv, sizeof(item_tlv));

	struct qmi_hdr *h = (struct qmi_hdr *)buf;
	h->flags   = QMI_FLAG_REQ;
	h->txn_id  = txn_id;
	h->msg_id  = SNS_SMGR_REPORT_REQ_MSG_ID;
	h->msg_len = (uint16_t)off;
	return sizeof(struct qmi_hdr) + off;
}

static void emit_prop_changed(struct daemon_state *st, const char *prop);

static void parse_smgr_all_sensor_info_resp(struct daemon_state *st,
					    const uint8_t *payload, size_t len)
{
	uint16_t tlen = 0;
	const uint8_t *t = tlv_find(payload, len, 0x03, &tlen);
	if (!t || tlen < 1)
		return;

	uint8_t count = t[0];
	size_t pos = 1;
	bool prev_accel = st->has_accel;
	bool prev_light = st->has_light;
	bool prev_prox  = st->has_prox;

	for (uint8_t i = 0; i < count && pos + 2 <= tlen; i++) {
		uint8_t sid = t[pos];
		uint8_t nlen = t[pos + 1];
		pos += 2;
		if (pos + nlen > tlen)
			break;
		char name[64];
		size_t cp = nlen < sizeof(name) - 1 ? nlen : sizeof(name) - 1;
		memcpy(name, t + pos, cp);
		name[cp] = '\0';
		pos += nlen;

		fprintf(stderr, "mata-sensord: SMGR sensor id=%u name='%s'\n", sid, name);
		if (sid == SNS_SMGR_ID_ACCEL_V01)
			st->has_accel = true;
		else if (sid == SNS_SMGR_ID_PROX_LIGHT_V01) {
			st->has_light = true;
			st->has_prox  = true;
		}
	}

	if (st->has_accel != prev_accel)
		emit_prop_changed(st, "HasAccelerometer");
	if (st->has_light != prev_light)
		emit_prop_changed(st, "HasAmbientLight");
	if (st->has_prox != prev_prox)
		emit_prop_changed(st, "HasProximity");
}

static void parse_smgr_report_ind(struct daemon_state *st,
				  const uint8_t *payload, size_t len)
{
	uint16_t tlen = 0;
	const uint8_t *t = tlv_find(payload, len, 0x04, &tlen);
	if (!t || tlen < 1)
		return;

	uint8_t count = t[0];
	size_t pos = 1;
	/* Each sns_smgr_data_item_s_v01 is 21 bytes on wire: <BBiiiIBBB */
	for (uint8_t i = 0; i < count && pos + 21 <= tlen; i++, pos += 21) {
		uint8_t sid = t[pos];
		uint8_t dtype = t[pos + 1];
		int32_t d0 = (int32_t)get_le32(t + pos + 2);
		int32_t d1 = (int32_t)get_le32(t + pos + 6);
		int32_t d2 = (int32_t)get_le32(t + pos + 10);

		if (sid == SNS_SMGR_ID_ACCEL_V01 && dtype == SNS_SMGR_DATA_TYPE_PRIMARY_V01) {
			/* SAE -> Android frame (verified from sensors.mata.so) */
			double ax = (double)d1 / 65536.0;
			double ay = (double)d0 / 65536.0;
			double az = -(double)d2 / 65536.0;

			const char *new_ori = compute_orientation(ax, ay, az, st->orientation);
			const char *new_tilt = compute_tilt(ax, ay, az);
			if (st->debug)
				fprintf(stderr, "mata-sensord: ACCEL (%.2f, %.2f, %.2f) ori=%s tilt=%s\n",
					ax, ay, az, new_ori, new_tilt);
			if (strcmp(new_ori, st->orientation) != 0) {
				st->orientation = new_ori;
				emit_prop_changed(st, "AccelerometerOrientation");
			}
			if (strcmp(new_tilt, st->tilt) != 0) {
				st->tilt = new_tilt;
				emit_prop_changed(st, "AccelerometerTilt");
			}
		} else if (sid == SNS_SMGR_ID_PROX_LIGHT_V01 &&
			   dtype == SNS_SMGR_DATA_TYPE_SECONDARY_V01) {
			double lux = (double)d0 / 65536.0;
			if (lux < 0.0)
				lux = 0.0;
			if (fabs(lux - st->light_lux) >= 0.5) {
				st->light_lux = lux;
				if (st->debug)
					fprintf(stderr, "mata-sensord: LIGHT %.1f lux\n", lux);
				emit_prop_changed(st, "LightLevel");
			}
		} else if (sid == SNS_SMGR_ID_PROX_LIGHT_V01 &&
			   dtype == SNS_SMGR_DATA_TYPE_PRIMARY_V01) {
			bool near = ((d0 >> 16) != 0);
			if (near != st->prox_near) {
				st->prox_near = near;
				if (st->debug)
					fprintf(stderr, "mata-sensord: PROX near=%d\n", near);
				emit_prop_changed(st, "ProximityNear");
			}
		}
	}
}

#ifndef MATA_SENSORD_UNIT_TEST

static int qrtr_send_pkt(int fd, uint32_t node, uint32_t port,
			 const void *buf, size_t len)
{
	struct sockaddr_qrtr sq = {
		.sq_family = AF_QIPCRTR,
		.sq_node   = node,
		.sq_port   = port,
	};
	ssize_t n = sendto(fd, buf, len, 0, (struct sockaddr *)&sq, sizeof(sq));
	return (n == (ssize_t)len) ? 0 : -1;
}

static int qrtr_open_and_bind(uint32_t *out_node, uint32_t *out_port)
{
	int fd = socket(AF_QIPCRTR, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	if (fd < 0)
		return -1;

	int rcvbuf = 262144;
	setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &rcvbuf, sizeof(rcvbuf));

	/* Linux AF_QIPCRTR auto-binds on socket(); query our assigned node/port */
	struct sockaddr_qrtr sq;
	memset(&sq, 0, sizeof(sq));
	socklen_t sl = sizeof(sq);
	if (getsockname(fd, (struct sockaddr *)&sq, &sl) < 0) {
		close(fd);
		return -1;
	}
	if (out_node) *out_node = sq.sq_node;
	if (out_port) *out_port = sq.sq_port;
	return fd;
}

static int qrtr_publish_service(int fd, uint32_t my_node, uint32_t my_port,
				uint32_t service, uint32_t version, uint32_t instance)
{
	struct qrtr_ctrl_pkt pkt;
	memset(&pkt, 0, sizeof(pkt));
	pkt.cmd             = QRTR_TYPE_NEW_SERVER;
	pkt.server.service  = service;
	pkt.server.instance = (instance << 8) | (version & 0xff);
	pkt.server.node     = my_node;
	pkt.server.port     = my_port;
	return qrtr_send_pkt(fd, my_node, QRTR_PORT_CTRL, &pkt, sizeof(pkt));
}

static int qrtr_new_lookup(int fd, uint32_t my_node, uint32_t service)
{
	struct qrtr_ctrl_pkt pkt;
	memset(&pkt, 0, sizeof(pkt));
	pkt.cmd            = QRTR_TYPE_NEW_LOOKUP;
	pkt.server.service = service;
	return qrtr_send_pkt(fd, my_node, QRTR_PORT_CTRL, &pkt, sizeof(pkt));
}

static void smgr_sync_streams(struct daemon_state *st)
{
	if (!st->smgr_up || st->smgr_fd < 0)
		return;

	uint8_t buf[128];
	size_t n;

	bool want_accel = (st->accel_claims.count > 0);
	if (want_accel != st->accel_streaming) {
		n = build_smgr_report_req(++st->next_txn_id, REPORT_ID_ACCEL,
					  want_accel ? SNS_SMGR_REPORT_ACTION_ADD_V01
						     : SNS_SMGR_REPORT_ACTION_DELETE_V01,
					  10, SNS_SMGR_ID_ACCEL_V01,
					  SNS_SMGR_DATA_TYPE_PRIMARY_V01, buf);
		if (qrtr_send_pkt(st->smgr_fd, st->smgr_node, st->smgr_port, buf, n) == 0) {
			st->accel_streaming = want_accel;
			fprintf(stderr, "mata-sensord: accel stream %s\n",
				want_accel ? "STARTED (10 Hz)" : "STOPPED");
		}
	}

	bool want_light = (st->light_claims.count > 0);
	if (want_light != st->light_streaming) {
		n = build_smgr_report_req(++st->next_txn_id, REPORT_ID_LIGHT,
					  want_light ? SNS_SMGR_REPORT_ACTION_ADD_V01
						     : SNS_SMGR_REPORT_ACTION_DELETE_V01,
					  2, SNS_SMGR_ID_PROX_LIGHT_V01,
					  SNS_SMGR_DATA_TYPE_SECONDARY_V01, buf);
		if (qrtr_send_pkt(st->smgr_fd, st->smgr_node, st->smgr_port, buf, n) == 0) {
			st->light_streaming = want_light;
			fprintf(stderr, "mata-sensord: light stream %s\n",
				want_light ? "STARTED (2 Hz)" : "STOPPED");
		}
	}

	bool want_prox = (st->prox_claims.count > 0);
	if (want_prox != st->prox_streaming) {
		n = build_smgr_report_req(++st->next_txn_id, REPORT_ID_PROX,
					  want_prox ? SNS_SMGR_REPORT_ACTION_ADD_V01
						    : SNS_SMGR_REPORT_ACTION_DELETE_V01,
					  2, SNS_SMGR_ID_PROX_LIGHT_V01,
					  SNS_SMGR_DATA_TYPE_PRIMARY_V01, buf);
		if (qrtr_send_pkt(st->smgr_fd, st->smgr_node, st->smgr_port, buf, n) == 0) {
			st->prox_streaming = want_prox;
			fprintf(stderr, "mata-sensord: prox stream %s\n",
				want_prox ? "STARTED (2 Hz)" : "STOPPED");
		}
	}
}

/* ---------- Claim tracking ---------- */

static void claim_add(struct claim_list *cl, const char *sender)
{
	if (!sender)
		return;
	for (int i = 0; i < cl->count; i++) {
		if (strcmp(cl->senders[i], sender) == 0)
			return;
	}
	if (cl->count < MAX_CLAIMANTS)
		cl->senders[cl->count++] = strdup(sender);
}

static void claim_remove(struct claim_list *cl, const char *sender)
{
	if (!sender)
		return;
	for (int i = 0; i < cl->count; i++) {
		if (strcmp(cl->senders[i], sender) == 0) {
			free(cl->senders[i]);
			cl->senders[i] = cl->senders[--cl->count];
			return;
		}
	}
}

/* ---------- D-Bus (sd-bus) net.hadess.SensorProxy ---------- */

static void emit_prop_changed(struct daemon_state *st, const char *prop)
{
	if (!st->bus)
		return;
	sd_bus_emit_properties_changed(st->bus, "/net/hadess/SensorProxy",
				       "net.hadess.SensorProxy", prop, NULL);
}

static int prop_has_accel(sd_bus *bus, const char *path, const char *iface,
			  const char *prop, sd_bus_message *reply, void *ud,
			  sd_bus_error *err)
{
	(void)bus; (void)path; (void)iface; (void)prop; (void)err;
	struct daemon_state *st = ud;
	return sd_bus_message_append(reply, "b", st->has_accel ? 1 : 0);
}

static int prop_orientation(sd_bus *bus, const char *path, const char *iface,
			    const char *prop, sd_bus_message *reply, void *ud,
			    sd_bus_error *err)
{
	(void)bus; (void)path; (void)iface; (void)prop; (void)err;
	struct daemon_state *st = ud;
	return sd_bus_message_append(reply, "s", st->orientation);
}

static int prop_tilt(sd_bus *bus, const char *path, const char *iface,
		     const char *prop, sd_bus_message *reply, void *ud,
		     sd_bus_error *err)
{
	(void)bus; (void)path; (void)iface; (void)prop; (void)err;
	struct daemon_state *st = ud;
	return sd_bus_message_append(reply, "s", st->tilt);
}

static int prop_has_light(sd_bus *bus, const char *path, const char *iface,
			  const char *prop, sd_bus_message *reply, void *ud,
			  sd_bus_error *err)
{
	(void)bus; (void)path; (void)iface; (void)prop; (void)err;
	struct daemon_state *st = ud;
	return sd_bus_message_append(reply, "b", st->has_light ? 1 : 0);
}

static int prop_light_unit(sd_bus *bus, const char *path, const char *iface,
			   const char *prop, sd_bus_message *reply, void *ud,
			   sd_bus_error *err)
{
	(void)bus; (void)path; (void)iface; (void)prop; (void)ud; (void)err;
	return sd_bus_message_append(reply, "s", "lux");
}

static int prop_light_level(sd_bus *bus, const char *path, const char *iface,
			    const char *prop, sd_bus_message *reply, void *ud,
			    sd_bus_error *err)
{
	(void)bus; (void)path; (void)iface; (void)prop; (void)err;
	struct daemon_state *st = ud;
	return sd_bus_message_append(reply, "d", st->light_lux);
}

static int prop_has_prox(sd_bus *bus, const char *path, const char *iface,
			 const char *prop, sd_bus_message *reply, void *ud,
			 sd_bus_error *err)
{
	(void)bus; (void)path; (void)iface; (void)prop; (void)err;
	struct daemon_state *st = ud;
	return sd_bus_message_append(reply, "b", st->has_prox ? 1 : 0);
}

static int prop_prox_near(sd_bus *bus, const char *path, const char *iface,
			  const char *prop, sd_bus_message *reply, void *ud,
			  sd_bus_error *err)
{
	(void)bus; (void)path; (void)iface; (void)prop; (void)err;
	struct daemon_state *st = ud;
	return sd_bus_message_append(reply, "b", st->prox_near ? 1 : 0);
}

static int method_claim_accel(sd_bus_message *m, void *ud, sd_bus_error *err)
{
	(void)err;
	struct daemon_state *st = ud;
	claim_add(&st->accel_claims, sd_bus_message_get_sender(m));
	smgr_sync_streams(st);
	return sd_bus_reply_method_return(m, "");
}

static int method_release_accel(sd_bus_message *m, void *ud, sd_bus_error *err)
{
	(void)err;
	struct daemon_state *st = ud;
	claim_remove(&st->accel_claims, sd_bus_message_get_sender(m));
	smgr_sync_streams(st);
	return sd_bus_reply_method_return(m, "");
}

static int method_claim_light(sd_bus_message *m, void *ud, sd_bus_error *err)
{
	(void)err;
	struct daemon_state *st = ud;
	claim_add(&st->light_claims, sd_bus_message_get_sender(m));
	smgr_sync_streams(st);
	return sd_bus_reply_method_return(m, "");
}

static int method_release_light(sd_bus_message *m, void *ud, sd_bus_error *err)
{
	(void)err;
	struct daemon_state *st = ud;
	claim_remove(&st->light_claims, sd_bus_message_get_sender(m));
	smgr_sync_streams(st);
	return sd_bus_reply_method_return(m, "");
}

static int method_claim_prox(sd_bus_message *m, void *ud, sd_bus_error *err)
{
	(void)err;
	struct daemon_state *st = ud;
	claim_add(&st->prox_claims, sd_bus_message_get_sender(m));
	smgr_sync_streams(st);
	return sd_bus_reply_method_return(m, "");
}

static int method_release_prox(sd_bus_message *m, void *ud, sd_bus_error *err)
{
	(void)err;
	struct daemon_state *st = ud;
	claim_remove(&st->prox_claims, sd_bus_message_get_sender(m));
	smgr_sync_streams(st);
	return sd_bus_reply_method_return(m, "");
}

static const sd_bus_vtable sensor_proxy_vtable[] = {
	SD_BUS_VTABLE_START(0),
	SD_BUS_PROPERTY("HasAccelerometer", "b", prop_has_accel, 0,
			SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
	SD_BUS_PROPERTY("AccelerometerOrientation", "s", prop_orientation, 0,
			SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
	SD_BUS_PROPERTY("AccelerometerTilt", "s", prop_tilt, 0,
			SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
	SD_BUS_PROPERTY("HasAmbientLight", "b", prop_has_light, 0,
			SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
	SD_BUS_PROPERTY("LightLevelUnit", "s", prop_light_unit, 0,
			SD_BUS_VTABLE_PROPERTY_CONST),
	SD_BUS_PROPERTY("LightLevel", "d", prop_light_level, 0,
			SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
	SD_BUS_PROPERTY("HasProximity", "b", prop_has_prox, 0,
			SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
	SD_BUS_PROPERTY("ProximityNear", "b", prop_prox_near, 0,
			SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
	SD_BUS_METHOD("ClaimAccelerometer", "", "", method_claim_accel,
		      SD_BUS_VTABLE_UNPRIVILEGED),
	SD_BUS_METHOD("ReleaseAccelerometer", "", "", method_release_accel,
		      SD_BUS_VTABLE_UNPRIVILEGED),
	SD_BUS_METHOD("ClaimLight", "", "", method_claim_light,
		      SD_BUS_VTABLE_UNPRIVILEGED),
	SD_BUS_METHOD("ReleaseLight", "", "", method_release_light,
		      SD_BUS_VTABLE_UNPRIVILEGED),
	SD_BUS_METHOD("ClaimProximity", "", "", method_claim_prox,
		      SD_BUS_VTABLE_UNPRIVILEGED),
	SD_BUS_METHOD("ReleaseProximity", "", "", method_release_prox,
		      SD_BUS_VTABLE_UNPRIVILEGED),
	SD_BUS_VTABLE_END
};

static int prop_has_compass(sd_bus *bus, const char *path, const char *iface,
			    const char *prop, sd_bus_message *reply, void *ud,
			    sd_bus_error *err)
{
	(void)bus; (void)path; (void)iface; (void)prop; (void)ud; (void)err;
	return sd_bus_message_append(reply, "b", 0);
}

static int prop_compass_heading(sd_bus *bus, const char *path, const char *iface,
				const char *prop, sd_bus_message *reply, void *ud,
				sd_bus_error *err)
{
	(void)bus; (void)path; (void)iface; (void)prop; (void)ud; (void)err;
	return sd_bus_message_append(reply, "d", -1.0);
}

static int method_noop(sd_bus_message *m, void *ud, sd_bus_error *err)
{
	(void)ud; (void)err;
	return sd_bus_reply_method_return(m, "");
}

static const sd_bus_vtable compass_proxy_vtable[] = {
	SD_BUS_VTABLE_START(0),
	SD_BUS_PROPERTY("HasCompass", "b", prop_has_compass, 0,
			SD_BUS_VTABLE_PROPERTY_CONST),
	SD_BUS_PROPERTY("CompassHeading", "d", prop_compass_heading, 0,
			SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
	SD_BUS_METHOD("ClaimCompass", "", "", method_noop,
		      SD_BUS_VTABLE_UNPRIVILEGED),
	SD_BUS_METHOD("ReleaseCompass", "", "", method_noop,
		      SD_BUS_VTABLE_UNPRIVILEGED),
	SD_BUS_VTABLE_END
};

static int on_name_owner_changed(sd_bus_message *m, void *ud, sd_bus_error *err)
{
	(void)err;
	struct daemon_state *st = ud;
	const char *name = NULL, *old_owner = NULL, *new_owner = NULL;
	if (sd_bus_message_read(m, "sss", &name, &old_owner, &new_owner) >= 0) {
		if (old_owner && old_owner[0] && (!new_owner || !new_owner[0])) {
			claim_remove(&st->accel_claims, old_owner);
			claim_remove(&st->light_claims, old_owner);
			claim_remove(&st->prox_claims, old_owner);
			smgr_sync_streams(st);
		}
	}
	return 0;
}

static int try_connect_dbus(struct daemon_state *st)
{
	if (st->bus)
		return 0;
	int r = sd_bus_open_system(&st->bus);
	if (r < 0)
		return r;

	r = sd_bus_add_object_vtable(st->bus, NULL, "/net/hadess/SensorProxy",
				     "net.hadess.SensorProxy",
				     sensor_proxy_vtable, st);
	if (r < 0)
		goto fail;

	r = sd_bus_add_object_vtable(st->bus, NULL, "/net/hadess/SensorProxy/Compass",
				     "net.hadess.SensorProxy.Compass",
				     compass_proxy_vtable, st);
	if (r < 0)
		goto fail;

	r = sd_bus_match_signal(st->bus, NULL, "org.freedesktop.DBus",
				"/org/freedesktop/DBus", "org.freedesktop.DBus",
				"NameOwnerChanged", on_name_owner_changed, st);
	if (r < 0)
		goto fail;

	r = sd_bus_request_name(st->bus, "net.hadess.SensorProxy", 0);
	if (r < 0)
		goto fail;

	fprintf(stderr, "mata-sensord: claimed D-Bus name net.hadess.SensorProxy\n");
	return 0;

fail:
	sd_bus_unref(st->bus);
	st->bus = NULL;
	return r;
}

static void handle_reg_fd(struct daemon_state *st)
{
	uint8_t buf[2048];
	struct sockaddr_qrtr src;
	socklen_t sl = sizeof(src);
	ssize_t n = recvfrom(st->reg_fd, buf, sizeof(buf), 0,
			     (struct sockaddr *)&src, &sl);
	if (n <= 0)
		return;
	if (src.sq_port == QRTR_PORT_CTRL) {
		if (st->debug && (size_t)n >= sizeof(struct qrtr_ctrl_pkt)) {
			const struct qrtr_ctrl_pkt *cp = (const struct qrtr_ctrl_pkt *)buf;
			fprintf(stderr, "mata-sensord: REG2 CTRL cmd=%u svc=%u node=%u port=%u\n",
				cp->cmd, cp->server.service, cp->server.node, cp->server.port);
		}
		return;
	}
	if (st->debug && (size_t)n >= sizeof(struct qmi_hdr)) {
		const struct qmi_hdr *rh = (const struct qmi_hdr *)buf;
		if (rh->msg_id != SNS_REG_GROUP_READ_MSG_ID || rh->flags != QMI_FLAG_REQ)
			fprintf(stderr, "mata-sensord: REG2 PKT from (%u,%u) n=%zd flags=0x%02x txn=%u msg=0x%04x len=%u\n",
				src.sq_node, src.sq_port, n, rh->flags, rh->txn_id, rh->msg_id, rh->msg_len);
	}

	uint8_t resp[1024];
	size_t rlen = handle_sns_reg2_packet(st, buf, (size_t)n, resp, sizeof(resp));
	if (rlen > 0) {
		if (qrtr_send_pkt(st->reg_fd, src.sq_node, src.sq_port, resp, rlen) < 0)
			fprintf(stderr, "mata-sensord: REG2 sendto failed: %s\n", strerror(errno));
	}
}

static void handle_smgr_fd(struct daemon_state *st)
{
	uint8_t buf[4096];
	struct sockaddr_qrtr src;
	socklen_t sl = sizeof(src);
	ssize_t n = recvfrom(st->smgr_fd, buf, sizeof(buf), 0,
			     (struct sockaddr *)&src, &sl);
	if (n <= 0)
		return;

	if (src.sq_port == QRTR_PORT_CTRL && (size_t)n >= sizeof(struct qrtr_ctrl_pkt)) {
		const struct qrtr_ctrl_pkt *cp = (const struct qrtr_ctrl_pkt *)buf;
		if (cp->cmd == QRTR_TYPE_NEW_SERVER && cp->server.service == SNS_SMGR_SVC_ID) {
			st->smgr_up   = true;
			st->smgr_node = cp->server.node;
			st->smgr_port = cp->server.port;
			fprintf(stderr, "mata-sensord: discovered SNS_SMGR at node=%u port=%u\n",
				st->smgr_node, st->smgr_port);

			uint8_t req[32];
			size_t rlen = build_smgr_all_sensor_info_req(++st->next_txn_id, req);
			qrtr_send_pkt(st->smgr_fd, st->smgr_node, st->smgr_port, req, rlen);
			smgr_sync_streams(st);
		} else if (cp->cmd == QRTR_TYPE_DEL_SERVER &&
			   cp->server.service == SNS_SMGR_SVC_ID) {
			st->smgr_up = false;
			st->accel_streaming = false;
			st->light_streaming = false;
			st->prox_streaming  = false;
			fprintf(stderr, "mata-sensord: SNS_SMGR went down\n");
		}
		return;
	}

	if ((size_t)n < sizeof(struct qmi_hdr))
		return;
	const struct qmi_hdr *h = (const struct qmi_hdr *)buf;
	const uint8_t *payload = buf + sizeof(struct qmi_hdr);
	size_t plen = (size_t)n - sizeof(struct qmi_hdr);
	if (plen > h->msg_len)
		plen = h->msg_len;

	if (h->flags == QMI_FLAG_RESP && h->msg_id == SNS_SMGR_ALL_SENSOR_INFO_REQ_MSG_ID) {
		parse_smgr_all_sensor_info_resp(st, payload, plen);
	} else if (h->flags == QMI_FLAG_RESP && h->msg_id == SNS_SMGR_REPORT_REQ_MSG_ID) {
		uint16_t clen = 0, rlen2 = 0, alen = 0;
		const uint8_t *c = tlv_find(payload, plen, 0x02, &clen);
		const uint8_t *rid = tlv_find(payload, plen, 0x03, &rlen2);
		const uint8_t *ack = tlv_find(payload, plen, 0x04, &alen);
		fprintf(stderr, "mata-sensord: SMGR REPORT_RESP rid=%u res=%u/%u ack=%u\n",
			(rid && rlen2 >= 1) ? rid[0] : 0,
			(c && clen >= 2) ? c[0] : 0xff,
			(c && clen >= 2) ? c[1] : 0xff,
			(ack && alen >= 1) ? ack[0] : 0xff);
	} else if (h->flags == QMI_FLAG_IND && h->msg_id == SNS_SMGR_REPORT_IND_MSG_ID) {
		parse_smgr_report_ind(st, payload, plen);
	}
}

int main(int argc, char **argv)
{
	struct daemon_state st;
	memset(&st, 0, sizeof(st));
	st.reg_fd      = -1;
	st.smgr_fd     = -1;
	st.orientation = "undefined";
	st.tilt        = "undefined";

	const char *reg_path = SNS_REG_CACHE_PATH;
	for (int i = 1; i < argc; i++) {
		if (strcmp(argv[i], "--debug") == 0)
			st.debug = true;
		else if (strcmp(argv[i], "--reg") == 0 && i + 1 < argc)
			reg_path = argv[++i];
	}

	signal(SIGINT, handle_sig);
	signal(SIGTERM, handle_sig);

	if (ensure_sns_reg_loaded(&st, reg_path) < 0)
		fprintf(stderr, "mata-sensord: continuing without sns.reg (SLPI reads will fail)\n");

	uint32_t reg_node = 0, reg_port = 0;
	st.reg_fd = qrtr_open_and_bind(&reg_node, &reg_port);
	if (st.reg_fd < 0) {
		fprintf(stderr, "mata-sensord: AF_QIPCRTR open failed: %s\n", strerror(errno));
		return 1;
	}
	if (qrtr_publish_service(st.reg_fd, reg_node, reg_port, SNS_REG2_SVC_ID, 2, 0) < 0) {
		fprintf(stderr, "mata-sensord: failed to publish SNS_REG2_SVC: %s\n",
			strerror(errno));
		return 1;
	}
	fprintf(stderr, "mata-sensord: published SNS_REG2_SVC (271 v2) on node=%u port=%u\n",
		reg_node, reg_port);

	uint32_t smgr_node = 0, smgr_port = 0;
	st.smgr_fd = qrtr_open_and_bind(&smgr_node, &smgr_port);
	if (st.smgr_fd < 0 || qrtr_new_lookup(st.smgr_fd, smgr_node, SNS_SMGR_SVC_ID) < 0) {
		fprintf(stderr, "mata-sensord: failed to start SNS_SMGR lookup: %s\n",
			strerror(errno));
		return 1;
	}

	try_connect_dbus(&st);

	while (!g_quit) {
		if (!st.bus)
			try_connect_dbus(&st);

		struct pollfd pfds[3];
		int nfds = 0;
		pfds[nfds++] = (struct pollfd){ .fd = st.reg_fd,  .events = POLLIN };
		pfds[nfds++] = (struct pollfd){ .fd = st.smgr_fd, .events = POLLIN };

		int timeout_ms = st.bus ? 5000 : 500;
		int bus_idx = -1;
		if (st.bus) {
			while (sd_bus_process(st.bus, NULL) > 0)
				;
			int bfd = sd_bus_get_fd(st.bus);
			int bev = sd_bus_get_events(st.bus);
			uint64_t usec = UINT64_MAX;
			sd_bus_get_timeout(st.bus, &usec);
			if (usec != UINT64_MAX) {
				int t = (int)(usec / 1000);
				if (t < timeout_ms)
					timeout_ms = t;
			}
			bus_idx = nfds;
			pfds[nfds++] = (struct pollfd){ .fd = bfd, .events = (short)bev };
		}

		int r = poll(pfds, (nfds_t)nfds, timeout_ms);
		if (r < 0) {
			if (errno == EINTR)
				continue;
			break;
		}
		if (pfds[0].revents & POLLIN)
			handle_reg_fd(&st);
		if (pfds[1].revents & POLLIN)
			handle_smgr_fd(&st);
		if (bus_idx >= 0 && pfds[bus_idx].revents) {
			while (sd_bus_process(st.bus, NULL) > 0)
				;
		}
	}

	if (st.bus)
		sd_bus_unref(st.bus);
	close(st.reg_fd);
	close(st.smgr_fd);
	return 0;
}

#else /* MATA_SENSORD_UNIT_TEST */

static void emit_prop_changed(struct daemon_state *st, const char *prop)
{
	(void)st;
	printf("  [emit] PropertiesChanged: %s\n", prop);
}

#include <assert.h>

int main(void)
{
	struct daemon_state st;
	memset(&st, 0, sizeof(st));
	st.reg_size    = 25468;
	st.orientation = "undefined";
	st.tilt        = "undefined";
	for (size_t i = 0; i < st.reg_size; i++)
		st.reg_buf[i] = (uint8_t)(i & 0xff);

	/* 1. Verify all 100 sns_reg_groups fit within 25468 bytes */
	assert(NUM_SNS_REG_GROUPS == 100);
	for (size_t i = 0; i < NUM_SNS_REG_GROUPS; i++) {
		assert((size_t)sns_reg_groups[i].offset + sns_reg_groups[i].size <= 25468);
	}

	/* 2. Test SNS_REG2 GROUP_READ_REQ_V02 for group 2690 (256 bytes @ offset 5888) */
	uint8_t req[32], resp[512];
	struct qmi_hdr *rh = (struct qmi_hdr *)req;
	rh->flags   = QMI_FLAG_REQ;
	rh->txn_id  = 42;
	rh->msg_id  = SNS_REG_GROUP_READ_MSG_ID;
	uint8_t gid2690[2];
	put_le16(gid2690, 2690);
	size_t plen = tlv_append(req + sizeof(*rh), 0, 0x01, gid2690, 2);
	rh->msg_len = (uint16_t)plen;

	size_t rlen = handle_sns_reg2_packet(&st, req, sizeof(*rh) + plen, resp, sizeof(resp));
	assert(rlen == sizeof(struct qmi_hdr) + (3 + 2) + (3 + 2) + (3 + 2 + 256));
	const struct qmi_hdr *wh = (const struct qmi_hdr *)resp;
	assert(wh->flags == QMI_FLAG_RESP && wh->txn_id == 42 && wh->msg_id == 0x0004);
	uint16_t tlen = 0;
	const uint8_t *d = tlv_find(resp + sizeof(*wh), wh->msg_len, 0x04, &tlen);
	assert(d && tlen == 258 && get_le16(d) == 256);
	assert(memcmp(d + 2, st.reg_buf + 5888, 256) == 0);

	/* 3. Test SNS_SMGR_ALL_SENSOR_INFO_REQ_V01 & SNS_SMGR_REPORT_REQ_V01 */
	uint8_t sreq[128];
	size_t alen = build_smgr_all_sensor_info_req(1, sreq);
	assert(alen == sizeof(struct qmi_hdr));
	size_t slen = build_smgr_report_req(7, REPORT_ID_ACCEL, SNS_SMGR_REPORT_ACTION_ADD_V01,
					    10, SNS_SMGR_ID_ACCEL_V01,
					    SNS_SMGR_DATA_TYPE_PRIMARY_V01, sreq);
	assert(slen == sizeof(struct qmi_hdr) + (3 + 1) + (3 + 1) + (3 + 2) + (3 + 1) + (3 + 20));

	/* 4. Test SNS_SMGR_ALL_SENSOR_INFO_RESP_V01 parsing */
	uint8_t info_tlv[64];
	uint8_t arr[] = { 2, 0, 5, 'A','C','C','E','L', 40, 4, 'P','R','O','X' };
	size_t ilen = tlv_append(info_tlv, 0, 0x03, arr, sizeof(arr));
	parse_smgr_all_sensor_info_resp(&st, info_tlv, ilen);
	assert(st.has_accel && st.has_light && st.has_prox);

	/* 5. Test SNS_SMGR_REPORT_IND_V01 for Accel (portrait upright: SAE X=+9.81 -> Android Y=+9.81) */
	uint8_t ind[64];
	uint8_t item[1 + 21];
	memset(item, 0, sizeof(item));
	item[0] = 1;
	item[1] = SNS_SMGR_ID_ACCEL_V01;
	item[2] = SNS_SMGR_DATA_TYPE_PRIMARY_V01;
	put_le32(item + 3, (uint32_t)(int32_t)(9.81 * 65536)); /* d0 -> Android Y = +9.81 */
	size_t ind_len = tlv_append(ind, 0, 0x04, item, sizeof(item));
	parse_smgr_report_ind(&st, ind, ind_len);
	assert(strcmp(st.orientation, "normal") == 0);
	assert(strcmp(st.tilt, "vertical") == 0);

	/* Rotate to left-up: SAE Y=+9.81 -> Android X=+9.81 */
	put_le32(item + 3, 0);
	put_le32(item + 7, (uint32_t)(int32_t)(9.81 * 65536));
	ind_len = tlv_append(ind, 0, 0x04, item, sizeof(item));
	parse_smgr_report_ind(&st, ind, ind_len);
	assert(strcmp(st.orientation, "left-up") == 0);

	/* Light = 245.5 lux */
	memset(item, 0, sizeof(item));
	item[0] = 1;
	item[1] = SNS_SMGR_ID_PROX_LIGHT_V01;
	item[2] = SNS_SMGR_DATA_TYPE_SECONDARY_V01;
	put_le32(item + 3, (uint32_t)(int32_t)(245.5 * 65536));
	ind_len = tlv_append(ind, 0, 0x04, item, sizeof(item));
	parse_smgr_report_ind(&st, ind, ind_len);
	assert(fabs(st.light_lux - 245.5) < 0.01);

	/* Proximity = NEAR (1 << 16) */
	item[2] = SNS_SMGR_DATA_TYPE_PRIMARY_V01;
	put_le32(item + 3, 1u << 16);
	ind_len = tlv_append(ind, 0, 0x04, item, sizeof(item));
	parse_smgr_report_ind(&st, ind, ind_len);
	assert(st.prox_near == true);

	/* 6. Test ensure_sns_reg_loaded on a temp file */
	FILE *tf = fopen("/tmp/test_sns.reg", "wb");
	assert(tf != NULL);
	assert(fwrite(st.reg_buf, 1, 25468, tf) == 25468);
	fclose(tf);
	st.reg_size = 0;
	assert(ensure_sns_reg_loaded(&st, "/tmp/test_sns.reg") == 0);
	assert(st.reg_size == 25468);
	unlink("/tmp/test_sns.reg");

	printf("ALL mata-sensord UNIT TESTS PASSED!\n");
	return 0;
}
#endif
