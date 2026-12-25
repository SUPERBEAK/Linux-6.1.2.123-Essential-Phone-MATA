/*
 * Essential Phone PH-1 (essential-mata) QMI UIM card_state normalizer
 *
 * Essential's MSM8998 MPSS firmware (2.0.c4-M2.0.10) reports OEM flag byte
 * card_state = 0x4e instead of standard QMI_UIM_CARD_STATE_PRESENT (0x01)
 * when a physical SIM card is inserted and its USIM/CSIM applications are
 * active. ModemManager rejects any card_state != 0x01 with:
 *   "Card error: unexpected card state: 0x4e" -> "sim-missing"
 *
 * Preloaded into ModemManager via LD_PRELOAD, this shim normalizes OEM
 * card_state values (> QMI_UIM_CARD_STATE_ERROR) to QMI_UIM_CARD_STATE_PRESENT
 * whenever valid SIM applications are present on the slot.
 */

#include <stdint.h>
#include <stddef.h>

#define MUSL_RTLD_NEXT ((void *)-1L)
extern void *dlsym(void *handle, const char *symbol);

struct glib_array {
	uint8_t *data;
	uint32_t len;
};

struct qmi_card_elem {
	uint32_t card_state;
	uint32_t upin_state;
	uint8_t  upin_retries;
	uint8_t  upuk_retries;
	uint16_t _pad;
	uint32_t error_code;
	struct glib_array *applications;
};

_Static_assert(sizeof(struct qmi_card_elem) == 24, "qmi_card_elem size mismatch");
_Static_assert(offsetof(struct qmi_card_elem, error_code) == 12, "error_code offset mismatch");
_Static_assert(offsetof(struct qmi_card_elem, applications) == 16, "applications offset mismatch");

typedef int (*orig_get_card_status_fn)(
	void *self,
	uint16_t *index_gw_primary,
	uint16_t *index_1x_primary,
	uint16_t *index_gw_secondary,
	uint16_t *index_1x_secondary,
	struct glib_array **cards,
	void **error);

int qmi_message_uim_get_card_status_output_get_card_status(
	void *self,
	uint16_t *index_gw_primary,
	uint16_t *index_1x_primary,
	uint16_t *index_gw_secondary,
	uint16_t *index_1x_secondary,
	struct glib_array **cards,
	void **error)
{
	static orig_get_card_status_fn orig_fn = NULL;
	struct glib_array *local_cards = NULL;
	struct glib_array **cards_out = cards ? cards : &local_cards;
	int ret;

	if (!orig_fn) {
		orig_fn = (orig_get_card_status_fn)dlsym(
			MUSL_RTLD_NEXT,
			"qmi_message_uim_get_card_status_output_get_card_status");
		if (!orig_fn)
			return 0;
	}

	ret = orig_fn(self, index_gw_primary, index_1x_primary,
		      index_gw_secondary, index_1x_secondary,
		      cards_out, error);
	if (ret && *cards_out && (*cards_out)->data) {
		struct qmi_card_elem *elems = (struct qmi_card_elem *)(*cards_out)->data;
		for (uint32_t i = 0; i < (*cards_out)->len; i++) {
			if (elems[i].card_state > 2 &&
			    elems[i].applications &&
			    elems[i].applications->len > 0) {
				elems[i].card_state = 1; /* QMI_UIM_CARD_STATE_PRESENT */
			}
		}
	}

	return ret;
}
