// SPDX-License-Identifier: GPL-2.0
/*
 * Sony IMX268 8MP CMOS Image Sensor Driver
 *
 * Based on Sony IMX258 / IMX355 V4L2 CCI drivers for Linux 6.12.
 */

#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/pm_runtime.h>
#include <linux/regulator/consumer.h>
#include <media/v4l2-cci.h>
#include <media/v4l2-ctrls.h>
#include <media/v4l2-device.h>
#include <media/v4l2-fwnode.h>

#define IMX268_REG_MODE_SELECT		CCI_REG8(0x0100)
#define IMX268_MODE_STANDBY		0x00
#define IMX268_MODE_STREAMING		0x01

#define IMX268_REG_ORIENTATION		CCI_REG8(0x0101)
#define IMX268_REG_RESET		CCI_REG8(0x0103)

#define IMX268_REG_CHIP_ID		CCI_REG16(0x0016)
#define IMX268_CHIP_ID			0x0268

#define IMX268_REG_VTS			CCI_REG16(0x0340)
#define IMX268_VTS_MAX			0xffff

#define IMX268_REG_EXPOSURE		CCI_REG16(0x0202)
#define IMX268_EXPOSURE_OFFSET		10
#define IMX268_EXPOSURE_MIN		4
#define IMX268_EXPOSURE_STEP		1

#define IMX268_REG_ANALOG_GAIN		CCI_REG16(0x0204)
/*
 * Linear Q4 analog gain (16 = 1.0x .. 256 = 16.0x), mapped to Sony
 * inverse-linear register code: reg = 512 - 512 / gain = 512 - 8192 / val.
 * Allows libcamera IPASoftIsp (which has no CameraSensorHelperImx268 and
 * falls back to linear gain) to drive the full 1x..16x range accurately.
 */
#define IMX268_ANA_GAIN_MIN		16
#define IMX268_ANA_GAIN_MAX		256
#define IMX268_ANA_GAIN_STEP		1
#define IMX268_ANA_GAIN_DEFAULT		16

#define IMX268_REG_GR_DIGITAL_GAIN	CCI_REG16(0x020e)
#define IMX268_REG_R_DIGITAL_GAIN	CCI_REG16(0x0210)
#define IMX268_REG_B_DIGITAL_GAIN	CCI_REG16(0x0212)
#define IMX268_REG_GB_DIGITAL_GAIN	CCI_REG16(0x0214)
#define IMX268_DGTL_GAIN_MIN		0x0100
#define IMX268_DGTL_GAIN_MAX		0x0fff
#define IMX268_DGTL_GAIN_STEP		1
#define IMX268_DGTL_GAIN_DEFAULT	0x0100

#define IMX268_REG_TEST_PATTERN		CCI_REG16(0x0600)

#define IMX268_NATIVE_WIDTH		3872U
#define IMX268_NATIVE_HEIGHT		2192U
#define IMX268_PIXEL_ARRAY_LEFT		0U
#define IMX268_PIXEL_ARRAY_TOP		0U
#define IMX268_PIXEL_ARRAY_WIDTH	3872U
#define IMX268_PIXEL_ARRAY_HEIGHT	2192U

#define IMX268_XCLK_FREQ		24000000U

static const char * const imx268_supply_name[] = {
	"vana",
	"vdig",
	"vif",
};

#define IMX268_NUM_SUPPLIES		ARRAY_SIZE(imx268_supply_name)

static const char * const imx268_test_pattern_menu[] = {
	"Disabled",
	"Solid Colour",
	"Eight Vertical Colour Bars",
	"Colour Bars With Fade to Grey",
	"Pseudorandom Sequence (PN9)",
};

static const s64 imx268_link_freq_menu[] = {
	349500000ULL, /* 3872x2192 @ 30 fps (699 Mbps/lane) */
	300000000ULL, /* 1288x728  @ 90 fps (600 Mbps/lane) */
};

static const struct cci_reg_sequence imx268_init_regs[] = {
	{ CCI_REG8(0x0136), 0x18 },
	{ CCI_REG8(0x0137), 0x00 },
	{ CCI_REG8(0x4e21), 0x04 },
	{ CCI_REG8(0x6b01), 0xb0 },
	{ CCI_REG8(0x6b02), 0xed },
	{ CCI_REG8(0x6b05), 0x66 },
	{ CCI_REG8(0x6b06), 0xfb },
	{ CCI_REG8(0x6b18), 0x3f },
	{ CCI_REG8(0x6b19), 0xff },
	{ CCI_REG8(0x6541), 0x01 },
};

static const struct cci_reg_sequence imx268_mode_3872x2192_regs[] = {
	{ CCI_REG8(0x0112), 0x0a },
	{ CCI_REG8(0x0113), 0x0a },
	{ CCI_REG8(0x0114), 0x03 },
	{ CCI_REG8(0x0301), 0x05 },
	{ CCI_REG8(0x0303), 0x02 },
	{ CCI_REG8(0x0305), 0x04 },
	{ CCI_REG8(0x0306), 0x00 },
	{ CCI_REG8(0x0307), 0xe9 },
	{ CCI_REG8(0x0309), 0x0a },
	{ CCI_REG8(0x030b), 0x02 },
	{ CCI_REG8(0x030d), 0x00 },
	{ CCI_REG8(0x030e), 0x00 },
	{ CCI_REG8(0x030f), 0x00 },
	{ CCI_REG8(0x0310), 0x00 },
	{ CCI_REG8(0x0820), 0x0a },
	{ CCI_REG8(0x0821), 0xec },
	{ CCI_REG8(0x0822), 0x00 },
	{ CCI_REG8(0x0823), 0x00 },
	{ CCI_REG8(0x0342), 0x10 },
	{ CCI_REG8(0x0343), 0x68 },
	{ CCI_REG8(0x0340), 0x08 },
	{ CCI_REG8(0x0341), 0xaa },
	{ CCI_REG8(0x0344), 0x00 },
	{ CCI_REG8(0x0345), 0x00 },
	{ CCI_REG8(0x0346), 0x00 },
	{ CCI_REG8(0x0347), 0x00 },
	{ CCI_REG8(0x0348), 0x0f },
	{ CCI_REG8(0x0349), 0x1f },
	{ CCI_REG8(0x034a), 0x08 },
	{ CCI_REG8(0x034b), 0x8f },
	{ CCI_REG8(0x0381), 0x01 },
	{ CCI_REG8(0x0383), 0x01 },
	{ CCI_REG8(0x0385), 0x01 },
	{ CCI_REG8(0x0387), 0x01 },
	{ CCI_REG8(0x0900), 0x00 },
	{ CCI_REG8(0x0901), 0x11 },
	{ CCI_REG8(0x0401), 0x00 },
	{ CCI_REG8(0x0404), 0x00 },
	{ CCI_REG8(0x0405), 0x10 },
	{ CCI_REG8(0x0408), 0x00 },
	{ CCI_REG8(0x0409), 0x00 },
	{ CCI_REG8(0x040a), 0x00 },
	{ CCI_REG8(0x040b), 0x00 },
	{ CCI_REG8(0x040c), 0x0f },
	{ CCI_REG8(0x040d), 0x20 },
	{ CCI_REG8(0x040e), 0x08 },
	{ CCI_REG8(0x040f), 0x90 },
	{ CCI_REG8(0x300d), 0x00 },
	{ CCI_REG8(0x034c), 0x0f },
	{ CCI_REG8(0x034d), 0x20 },
	{ CCI_REG8(0x034e), 0x08 },
	{ CCI_REG8(0x034f), 0x90 },
	{ CCI_REG8(0x0202), 0x08 },
	{ CCI_REG8(0x0203), 0xa0 },
	{ CCI_REG8(0x0204), 0x00 },
	{ CCI_REG8(0x0205), 0x00 },
	{ CCI_REG8(0x020e), 0x01 },
	{ CCI_REG8(0x020f), 0x00 },
	{ CCI_REG8(0x0210), 0x01 },
	{ CCI_REG8(0x0211), 0x00 },
	{ CCI_REG8(0x0212), 0x01 },
	{ CCI_REG8(0x0213), 0x00 },
	{ CCI_REG8(0x0214), 0x01 },
	{ CCI_REG8(0x0215), 0x00 },
	{ CCI_REG8(0x6568), 0x00 },
	{ CCI_REG8(0x6b11), 0x8f },
	{ CCI_REG8(0x6b12), 0xab },
	{ CCI_REG8(0x6b13), 0xaa },
	{ CCI_REG8(0x0220), 0x00 },
	{ CCI_REG8(0x0b00), 0x01 },
};

static const struct cci_reg_sequence imx268_mode_1288x728_regs[] = {
	{ CCI_REG8(0x0112), 0x0a },
	{ CCI_REG8(0x0113), 0x0a },
	{ CCI_REG8(0x0114), 0x03 },
	{ CCI_REG8(0x0301), 0x05 },
	{ CCI_REG8(0x0303), 0x02 },
	{ CCI_REG8(0x0305), 0x04 },
	{ CCI_REG8(0x0306), 0x00 },
	{ CCI_REG8(0x0307), 0xc8 },
	{ CCI_REG8(0x0309), 0x0a },
	{ CCI_REG8(0x030b), 0x02 },
	{ CCI_REG8(0x030d), 0x00 },
	{ CCI_REG8(0x030e), 0x00 },
	{ CCI_REG8(0x030f), 0x00 },
	{ CCI_REG8(0x0310), 0x00 },
	{ CCI_REG8(0x0820), 0x09 },
	{ CCI_REG8(0x0821), 0x60 },
	{ CCI_REG8(0x0822), 0x00 },
	{ CCI_REG8(0x0823), 0x00 },
	{ CCI_REG8(0x0342), 0x0d },
	{ CCI_REG8(0x0343), 0x48 },
	{ CCI_REG8(0x0340), 0x03 },
	{ CCI_REG8(0x0341), 0x0e },
	{ CCI_REG8(0x0344), 0x00 },
	{ CCI_REG8(0x0345), 0x00 },
	{ CCI_REG8(0x0346), 0x00 },
	{ CCI_REG8(0x0347), 0x04 },
	{ CCI_REG8(0x0348), 0x0f },
	{ CCI_REG8(0x0349), 0x1f },
	{ CCI_REG8(0x034a), 0x08 },
	{ CCI_REG8(0x034b), 0x8b },
	{ CCI_REG8(0x0381), 0x01 },
	{ CCI_REG8(0x0383), 0x01 },
	{ CCI_REG8(0x0385), 0x03 },
	{ CCI_REG8(0x0387), 0x03 },
	{ CCI_REG8(0x0900), 0x01 },
	{ CCI_REG8(0x0901), 0x22 },
	{ CCI_REG8(0x0401), 0x01 },
	{ CCI_REG8(0x0404), 0x00 },
	{ CCI_REG8(0x0405), 0x18 },
	{ CCI_REG8(0x0408), 0x00 },
	{ CCI_REG8(0x0409), 0x00 },
	{ CCI_REG8(0x040a), 0x00 },
	{ CCI_REG8(0x040b), 0x00 },
	{ CCI_REG8(0x040c), 0x07 },
	{ CCI_REG8(0x040d), 0x8e },
	{ CCI_REG8(0x040e), 0x02 },
	{ CCI_REG8(0x040f), 0xd8 },
	{ CCI_REG8(0x300d), 0x01 },
	{ CCI_REG8(0x034c), 0x05 },
	{ CCI_REG8(0x034d), 0x08 },
	{ CCI_REG8(0x034e), 0x02 },
	{ CCI_REG8(0x034f), 0xd8 },
	{ CCI_REG8(0x0202), 0x03 },
	{ CCI_REG8(0x0203), 0x04 },
	{ CCI_REG8(0x0204), 0x00 },
	{ CCI_REG8(0x0205), 0x00 },
	{ CCI_REG8(0x020e), 0x01 },
	{ CCI_REG8(0x020f), 0x00 },
	{ CCI_REG8(0x0210), 0x01 },
	{ CCI_REG8(0x0211), 0x00 },
	{ CCI_REG8(0x0212), 0x01 },
	{ CCI_REG8(0x0213), 0x00 },
	{ CCI_REG8(0x0214), 0x01 },
	{ CCI_REG8(0x0215), 0x00 },
	{ CCI_REG8(0x6568), 0x00 },
	{ CCI_REG8(0x6b11), 0x8f },
	{ CCI_REG8(0x6b12), 0xab },
	{ CCI_REG8(0x6b13), 0xaa },
	{ CCI_REG8(0x0220), 0x00 },
	{ CCI_REG8(0x0b00), 0x01 },
};

static const struct cci_reg_sequence imx268_mode_1936x1096_regs[] = {
	{ CCI_REG8(0x0112), 0x0a },
	{ CCI_REG8(0x0113), 0x0a },
	{ CCI_REG8(0x0114), 0x03 },
	{ CCI_REG8(0x0301), 0x05 },
	{ CCI_REG8(0x0303), 0x02 },
	{ CCI_REG8(0x0305), 0x04 },
	{ CCI_REG8(0x0306), 0x00 },
	{ CCI_REG8(0x0307), 0xc8 },
	{ CCI_REG8(0x0309), 0x0a },
	{ CCI_REG8(0x030b), 0x02 },
	{ CCI_REG8(0x030d), 0x00 },
	{ CCI_REG8(0x030e), 0x00 },
	{ CCI_REG8(0x030f), 0x00 },
	{ CCI_REG8(0x0310), 0x00 },
	{ CCI_REG8(0x0820), 0x09 },
	{ CCI_REG8(0x0821), 0x60 },
	{ CCI_REG8(0x0822), 0x00 },
	{ CCI_REG8(0x0823), 0x00 },
	{ CCI_REG8(0x0342), 0x10 },
	{ CCI_REG8(0x0343), 0x68 },
	{ CCI_REG8(0x0340), 0x07 },
	{ CCI_REG8(0x0341), 0x70 },
	{ CCI_REG8(0x0344), 0x00 },
	{ CCI_REG8(0x0345), 0x00 },
	{ CCI_REG8(0x0346), 0x00 },
	{ CCI_REG8(0x0347), 0x00 },
	{ CCI_REG8(0x0348), 0x0f },
	{ CCI_REG8(0x0349), 0x1f },
	{ CCI_REG8(0x034a), 0x08 },
	{ CCI_REG8(0x034b), 0x8f },
	{ CCI_REG8(0x0381), 0x01 },
	{ CCI_REG8(0x0383), 0x01 },
	{ CCI_REG8(0x0385), 0x01 },
	{ CCI_REG8(0x0387), 0x01 },
	{ CCI_REG8(0x0900), 0x01 },
	{ CCI_REG8(0x0901), 0x22 },
	{ CCI_REG8(0x0401), 0x00 },
	{ CCI_REG8(0x0404), 0x00 },
	{ CCI_REG8(0x0405), 0x10 },
	{ CCI_REG8(0x0408), 0x00 },
	{ CCI_REG8(0x0409), 0x00 },
	{ CCI_REG8(0x040a), 0x00 },
	{ CCI_REG8(0x040b), 0x00 },
	{ CCI_REG8(0x040c), 0x07 },
	{ CCI_REG8(0x040d), 0x90 },
	{ CCI_REG8(0x040e), 0x04 },
	{ CCI_REG8(0x040f), 0x48 },
	{ CCI_REG8(0x300d), 0x00 },
	{ CCI_REG8(0x034c), 0x07 },
	{ CCI_REG8(0x034d), 0x90 },
	{ CCI_REG8(0x034e), 0x04 },
	{ CCI_REG8(0x034f), 0x48 },
	{ CCI_REG8(0x0202), 0x07 },
	{ CCI_REG8(0x0203), 0x66 },
	{ CCI_REG8(0x0204), 0x00 },
	{ CCI_REG8(0x0205), 0x00 },
	{ CCI_REG8(0x020e), 0x01 },
	{ CCI_REG8(0x020f), 0x00 },
	{ CCI_REG8(0x0210), 0x01 },
	{ CCI_REG8(0x0211), 0x00 },
	{ CCI_REG8(0x0212), 0x01 },
	{ CCI_REG8(0x0213), 0x00 },
	{ CCI_REG8(0x0214), 0x01 },
	{ CCI_REG8(0x0215), 0x00 },
	{ CCI_REG8(0x6568), 0x00 },
	{ CCI_REG8(0x6b11), 0x8f },
	{ CCI_REG8(0x6b12), 0xab },
	{ CCI_REG8(0x6b13), 0xaa },
	{ CCI_REG8(0x0220), 0x00 },
	{ CCI_REG8(0x0b00), 0x01 },
};

struct imx268_mode {
	u32 width;
	u32 height;
	u32 llp;
	u32 vts_def;
	u32 vts_min;
	u32 link_freq_index;
	u64 pixel_rate;
	struct v4l2_rect crop;
	const struct cci_reg_sequence *regs;
	u32 num_regs;
};

static const struct imx268_mode imx268_modes[] = {
	{
		.width = 3872,
		.height = 2192,
		.llp = 4200,
		.vts_def = 2218,
		.vts_min = 2218,
		.link_freq_index = 0,
		.pixel_rate = 279600000ULL,
		.crop = {
			.left = 0,
			.top = 0,
			.width = 3872,
			.height = 2192,
		},
		.regs = imx268_mode_3872x2192_regs,
		.num_regs = ARRAY_SIZE(imx268_mode_3872x2192_regs),
	},
	{
		.width = 1936,
		.height = 1096,
		.llp = 4200,
		.vts_def = 1904,
		.vts_min = 1120,
		.link_freq_index = 1,
		.pixel_rate = 240000000ULL,
		.crop = {
			.left = 0,
			.top = 0,
			.width = 3872,
			.height = 2192,
		},
		.regs = imx268_mode_1936x1096_regs,
		.num_regs = ARRAY_SIZE(imx268_mode_1936x1096_regs),
	},
	{
		.width = 1288,
		.height = 728,
		.llp = 3400,
		.vts_def = 782,
		.vts_min = 782,
		.link_freq_index = 1,
		.pixel_rate = 240000000ULL,
		.crop = {
			.left = 0,
			.top = 4,
			.width = 3872,
			.height = 2184,
		},
		.regs = imx268_mode_1288x728_regs,
		.num_regs = ARRAY_SIZE(imx268_mode_1288x728_regs),
	},
};

struct imx268 {
	struct v4l2_subdev sd;
	struct media_pad pad;
	struct regmap *regmap;

	struct clk *clk;
	struct gpio_desc *reset_gpio;
	struct regulator_bulk_data supplies[IMX268_NUM_SUPPLIES];

	struct v4l2_ctrl_handler ctrl_handler;
	struct v4l2_ctrl *link_freq;
	struct v4l2_ctrl *pixel_rate;
	struct v4l2_ctrl *vblank;
	struct v4l2_ctrl *hblank;
	struct v4l2_ctrl *exposure;

	const struct imx268_mode *cur_mode;
};

static inline struct imx268 *to_imx268(struct v4l2_subdev *sd)
{
	return container_of(sd, struct imx268, sd);
}

static int imx268_set_ctrl(struct v4l2_ctrl *ctrl)
{
	struct imx268 *imx268 =
		container_of(ctrl->handler, struct imx268, ctrl_handler);
	struct i2c_client *client = v4l2_get_subdevdata(&imx268->sd);
	int ret = 0;

	if (ctrl->id == V4L2_CID_VBLANK) {
		s64 exp_max = imx268->cur_mode->height + ctrl->val -
			      IMX268_EXPOSURE_OFFSET;

		__v4l2_ctrl_modify_range(imx268->exposure,
					 imx268->exposure->minimum, exp_max,
					 imx268->exposure->step,
					 min(imx268->exposure->val, (s32)exp_max));
	}

	if (!pm_runtime_get_if_in_use(&client->dev))
		return 0;

	switch (ctrl->id) {
	case V4L2_CID_ANALOGUE_GAIN:
		ret = cci_write(imx268->regmap, IMX268_REG_ANALOG_GAIN,
				512 - 8192 / ctrl->val, NULL);
		break;
	case V4L2_CID_DIGITAL_GAIN:
		cci_write(imx268->regmap, IMX268_REG_GR_DIGITAL_GAIN, ctrl->val, &ret);
		cci_write(imx268->regmap, IMX268_REG_R_DIGITAL_GAIN, ctrl->val, &ret);
		cci_write(imx268->regmap, IMX268_REG_B_DIGITAL_GAIN, ctrl->val, &ret);
		cci_write(imx268->regmap, IMX268_REG_GB_DIGITAL_GAIN, ctrl->val, &ret);
		break;
	case V4L2_CID_EXPOSURE:
		ret = cci_write(imx268->regmap, IMX268_REG_EXPOSURE,
				ctrl->val, NULL);
		break;
	case V4L2_CID_VBLANK:
		ret = cci_write(imx268->regmap, IMX268_REG_VTS,
				imx268->cur_mode->height + ctrl->val, NULL);
		break;
	case V4L2_CID_TEST_PATTERN:
		ret = cci_write(imx268->regmap, IMX268_REG_TEST_PATTERN,
				ctrl->val, NULL);
		break;
	default:
		ret = -EINVAL;
		break;
	}

	pm_runtime_put(&client->dev);

	return ret;
}

static const struct v4l2_ctrl_ops imx268_ctrl_ops = {
	.s_ctrl = imx268_set_ctrl,
};

static int imx268_enum_mbus_code(struct v4l2_subdev *sd,
				 struct v4l2_subdev_state *state,
				 struct v4l2_subdev_mbus_code_enum *code)
{
	if (code->index > 0)
		return -EINVAL;

	code->code = MEDIA_BUS_FMT_SRGGB10_1X10;
	return 0;
}

static int imx268_enum_frame_size(struct v4l2_subdev *sd,
				  struct v4l2_subdev_state *state,
				  struct v4l2_subdev_frame_size_enum *fse)
{
	if (fse->index >= ARRAY_SIZE(imx268_modes))
		return -EINVAL;

	if (fse->code != MEDIA_BUS_FMT_SRGGB10_1X10)
		return -EINVAL;

	fse->min_width = imx268_modes[fse->index].width;
	fse->max_width = fse->min_width;
	fse->min_height = imx268_modes[fse->index].height;
	fse->max_height = fse->min_height;

	return 0;
}

static void imx268_update_pad_format(const struct imx268_mode *mode,
				     struct v4l2_mbus_framefmt *fmt)
{
	fmt->width = mode->width;
	fmt->height = mode->height;
	fmt->code = MEDIA_BUS_FMT_SRGGB10_1X10;
	fmt->field = V4L2_FIELD_NONE;
	fmt->colorspace = V4L2_COLORSPACE_RAW;
	fmt->ycbcr_enc = V4L2_YCBCR_ENC_DEFAULT;
	fmt->quantization = V4L2_QUANTIZATION_FULL_RANGE;
	fmt->xfer_func = V4L2_XFER_FUNC_NONE;
}

static int imx268_set_pad_format(struct v4l2_subdev *sd,
				 struct v4l2_subdev_state *state,
				 struct v4l2_subdev_format *fmt)
{
	struct imx268 *imx268 = to_imx268(sd);
	const struct imx268_mode *mode;
	struct v4l2_mbus_framefmt *framefmt;
	s64 hblank, vblank_def, vblank_min;

	mode = v4l2_find_nearest_size(imx268_modes, ARRAY_SIZE(imx268_modes),
				      width, height,
				      fmt->format.width, fmt->format.height);

	imx268_update_pad_format(mode, &fmt->format);
	framefmt = v4l2_subdev_state_get_format(state, fmt->pad);
	*framefmt = fmt->format;

	if (fmt->which == V4L2_SUBDEV_FORMAT_ACTIVE) {
		imx268->cur_mode = mode;

		__v4l2_ctrl_s_ctrl(imx268->link_freq, mode->link_freq_index);
		__v4l2_ctrl_modify_range(imx268->pixel_rate, mode->pixel_rate,
					 mode->pixel_rate, 1, mode->pixel_rate);

		hblank = mode->llp - mode->width;
		__v4l2_ctrl_modify_range(imx268->hblank, hblank, hblank, 1, hblank);

		vblank_def = mode->vts_def - mode->height;
		vblank_min = mode->vts_min - mode->height;
		__v4l2_ctrl_modify_range(imx268->vblank, vblank_min,
					 IMX268_VTS_MAX - mode->height, 1,
					 vblank_def);
		__v4l2_ctrl_s_ctrl(imx268->vblank, vblank_def);
	}

	return 0;
}

static int imx268_get_selection(struct v4l2_subdev *sd,
				struct v4l2_subdev_state *state,
				struct v4l2_subdev_selection *sel)
{
	struct imx268 *imx268 = to_imx268(sd);

	switch (sel->target) {
	case V4L2_SEL_TGT_CROP:
		sel->r = imx268->cur_mode->crop;
		return 0;
	case V4L2_SEL_TGT_NATIVE_SIZE:
		sel->r.left = 0;
		sel->r.top = 0;
		sel->r.width = IMX268_NATIVE_WIDTH;
		sel->r.height = IMX268_NATIVE_HEIGHT;
		return 0;
	case V4L2_SEL_TGT_CROP_DEFAULT:
	case V4L2_SEL_TGT_CROP_BOUNDS:
		sel->r.left = IMX268_PIXEL_ARRAY_LEFT;
		sel->r.top = IMX268_PIXEL_ARRAY_TOP;
		sel->r.width = IMX268_PIXEL_ARRAY_WIDTH;
		sel->r.height = IMX268_PIXEL_ARRAY_HEIGHT;
		return 0;
	}

	return -EINVAL;
}

static int imx268_init_state(struct v4l2_subdev *sd,
			     struct v4l2_subdev_state *state)
{
	struct v4l2_mbus_framefmt *fmt = v4l2_subdev_state_get_format(state, 0);

	imx268_update_pad_format(&imx268_modes[0], fmt);
	return 0;
}

static int imx268_power_on(struct device *dev)
{
	struct v4l2_subdev *sd = dev_get_drvdata(dev);
	struct imx268 *imx268 = to_imx268(sd);
	int ret;

	ret = regulator_bulk_enable(IMX268_NUM_SUPPLIES, imx268->supplies);
	if (ret) {
		dev_err(dev, "failed to enable regulators: %d\n", ret);
		return ret;
	}

	ret = clk_prepare_enable(imx268->clk);
	if (ret) {
		dev_err(dev, "failed to enable clock: %d\n", ret);
		regulator_bulk_disable(IMX268_NUM_SUPPLIES, imx268->supplies);
		return ret;
	}

	if (imx268->reset_gpio) {
		usleep_range(1000, 2000);
		gpiod_set_value_cansleep(imx268->reset_gpio, 0);
		usleep_range(8000, 10000);
	}

	return 0;
}

static int imx268_power_off(struct device *dev)
{
	struct v4l2_subdev *sd = dev_get_drvdata(dev);
	struct imx268 *imx268 = to_imx268(sd);

	if (imx268->reset_gpio)
		gpiod_set_value_cansleep(imx268->reset_gpio, 1);

	clk_disable_unprepare(imx268->clk);
	regulator_bulk_disable(IMX268_NUM_SUPPLIES, imx268->supplies);

	return 0;
}

static int imx268_start_streaming(struct imx268 *imx268)
{
	struct i2c_client *client = v4l2_get_subdevdata(&imx268->sd);
	int ret;

	ret = cci_write(imx268->regmap, IMX268_REG_RESET, 0x01, NULL);
	if (ret)
		return ret;

	fsleep(12000);

	ret = cci_multi_reg_write(imx268->regmap, imx268_init_regs,
				  ARRAY_SIZE(imx268_init_regs), NULL);
	if (ret) {
		dev_err(&client->dev, "failed to write init regs: %d\n", ret);
		return ret;
	}

	ret = cci_multi_reg_write(imx268->regmap, imx268->cur_mode->regs,
				  imx268->cur_mode->num_regs, NULL);
	if (ret) {
		dev_err(&client->dev, "failed to write mode regs: %d\n", ret);
		return ret;
	}

	ret = __v4l2_ctrl_handler_setup(&imx268->ctrl_handler);
	if (ret)
		return ret;

	return cci_write(imx268->regmap, IMX268_REG_MODE_SELECT,
			 IMX268_MODE_STREAMING, NULL);
}

static int imx268_set_stream(struct v4l2_subdev *sd, int enable)
{
	struct imx268 *imx268 = to_imx268(sd);
	struct i2c_client *client = v4l2_get_subdevdata(sd);
	struct v4l2_subdev_state *state;
	int ret = 0;

	state = v4l2_subdev_lock_and_get_active_state(sd);

	if (enable) {
		ret = pm_runtime_resume_and_get(&client->dev);
		if (ret < 0)
			goto unlock;

		ret = imx268_start_streaming(imx268);
		if (ret)
			pm_runtime_put(&client->dev);
	} else {
		cci_write(imx268->regmap, IMX268_REG_MODE_SELECT,
			  IMX268_MODE_STANDBY, NULL);
		pm_runtime_put(&client->dev);
	}

unlock:
	v4l2_subdev_unlock_state(state);
	return ret;
}

static int imx268_identify_module(struct imx268 *imx268)
{
	struct i2c_client *client = v4l2_get_subdevdata(&imx268->sd);
	u64 val;
	int ret;

	ret = cci_read(imx268->regmap, IMX268_REG_CHIP_ID, &val, NULL);
	if (ret) {
		dev_err(&client->dev, "failed to read chip id: %d\n", ret);
		return ret;
	}

	if (val != IMX268_CHIP_ID) {
		dev_err(&client->dev, "chip id mismatch: expected 0x%04x, got 0x%04llx\n",
			IMX268_CHIP_ID, val);
		return -EIO;
	}

	dev_info(&client->dev, "identified IMX268 sensor (chip id 0x%04llx)\n", val);
	return 0;
}

static int imx268_init_controls(struct imx268 *imx268)
{
	struct i2c_client *client = v4l2_get_subdevdata(&imx268->sd);
	struct v4l2_ctrl_handler *hdlr = &imx268->ctrl_handler;
	struct v4l2_fwnode_device_properties props;
	const struct imx268_mode *mode = imx268->cur_mode;
	s64 hblank, vblank_def, vblank_min;
	int ret;

	ret = v4l2_ctrl_handler_init(hdlr, 10);
	if (ret)
		return ret;

	imx268->link_freq = v4l2_ctrl_new_int_menu(hdlr, &imx268_ctrl_ops,
						   V4L2_CID_LINK_FREQ,
						   ARRAY_SIZE(imx268_link_freq_menu) - 1,
						   mode->link_freq_index,
						   imx268_link_freq_menu);
	if (imx268->link_freq)
		imx268->link_freq->flags |= V4L2_CTRL_FLAG_READ_ONLY;

	imx268->pixel_rate = v4l2_ctrl_new_std(hdlr, &imx268_ctrl_ops,
					       V4L2_CID_PIXEL_RATE,
					       mode->pixel_rate,
					       mode->pixel_rate, 1,
					       mode->pixel_rate);

	hblank = mode->llp - mode->width;
	imx268->hblank = v4l2_ctrl_new_std(hdlr, &imx268_ctrl_ops,
					   V4L2_CID_HBLANK, hblank, hblank,
					   1, hblank);
	if (imx268->hblank)
		imx268->hblank->flags |= V4L2_CTRL_FLAG_READ_ONLY;

	vblank_def = mode->vts_def - mode->height;
	vblank_min = mode->vts_min - mode->height;
	imx268->vblank = v4l2_ctrl_new_std(hdlr, &imx268_ctrl_ops,
					   V4L2_CID_VBLANK, vblank_min,
					   IMX268_VTS_MAX - mode->height, 1,
					   vblank_def);

	imx268->exposure = v4l2_ctrl_new_std(hdlr, &imx268_ctrl_ops,
					     V4L2_CID_EXPOSURE,
					     IMX268_EXPOSURE_MIN,
					     mode->vts_def - IMX268_EXPOSURE_OFFSET,
					     IMX268_EXPOSURE_STEP,
					     mode->vts_def - IMX268_EXPOSURE_OFFSET);

	v4l2_ctrl_new_std(hdlr, &imx268_ctrl_ops, V4L2_CID_ANALOGUE_GAIN,
			  IMX268_ANA_GAIN_MIN, IMX268_ANA_GAIN_MAX,
			  IMX268_ANA_GAIN_STEP, IMX268_ANA_GAIN_DEFAULT);

	v4l2_ctrl_new_std(hdlr, &imx268_ctrl_ops, V4L2_CID_DIGITAL_GAIN,
			  IMX268_DGTL_GAIN_MIN, IMX268_DGTL_GAIN_MAX,
			  IMX268_DGTL_GAIN_STEP, IMX268_DGTL_GAIN_DEFAULT);

	v4l2_ctrl_new_std_menu_items(hdlr, &imx268_ctrl_ops,
				     V4L2_CID_TEST_PATTERN,
				     ARRAY_SIZE(imx268_test_pattern_menu) - 1,
				     0, 0, imx268_test_pattern_menu);

	if (hdlr->error) {
		ret = hdlr->error;
		goto err_free;
	}

	ret = v4l2_fwnode_device_parse(&client->dev, &props);
	if (ret)
		goto err_free;

	ret = v4l2_ctrl_new_fwnode_properties(hdlr, &imx268_ctrl_ops, &props);
	if (ret)
		goto err_free;

	imx268->sd.ctrl_handler = hdlr;
	return 0;

err_free:
	v4l2_ctrl_handler_free(hdlr);
	return ret;
}

static const struct v4l2_subdev_video_ops imx268_video_ops = {
	.s_stream = imx268_set_stream,
};

static const struct v4l2_subdev_pad_ops imx268_pad_ops = {
	.enum_mbus_code = imx268_enum_mbus_code,
	.enum_frame_size = imx268_enum_frame_size,
	.get_fmt = v4l2_subdev_get_fmt,
	.set_fmt = imx268_set_pad_format,
	.get_selection = imx268_get_selection,
};

static const struct v4l2_subdev_ops imx268_subdev_ops = {
	.video = &imx268_video_ops,
	.pad = &imx268_pad_ops,
};

static const struct v4l2_subdev_internal_ops imx268_internal_ops = {
	.init_state = imx268_init_state,
};

static int imx268_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct imx268 *imx268;
	unsigned int i;
	u32 clk_rate;
	int ret;

	imx268 = devm_kzalloc(dev, sizeof(*imx268), GFP_KERNEL);
	if (!imx268)
		return -ENOMEM;

	imx268->regmap = devm_cci_regmap_init_i2c(client, 16);
	if (IS_ERR(imx268->regmap))
		return dev_err_probe(dev, PTR_ERR(imx268->regmap),
				     "failed to initialize CCI regmap\n");

	for (i = 0; i < IMX268_NUM_SUPPLIES; i++)
		imx268->supplies[i].supply = imx268_supply_name[i];

	ret = devm_regulator_bulk_get(dev, IMX268_NUM_SUPPLIES, imx268->supplies);
	if (ret)
		return dev_err_probe(dev, ret, "failed to get regulators\n");

	imx268->reset_gpio = devm_gpiod_get_optional(dev, "reset", GPIOD_OUT_HIGH);
	if (IS_ERR(imx268->reset_gpio))
		return dev_err_probe(dev, PTR_ERR(imx268->reset_gpio),
				     "failed to get reset gpio\n");

	imx268->clk = devm_clk_get(dev, NULL);
	if (IS_ERR(imx268->clk))
		return dev_err_probe(dev, PTR_ERR(imx268->clk),
				     "failed to get clock\n");

	clk_rate = clk_get_rate(imx268->clk);
	if (clk_rate != IMX268_XCLK_FREQ) {
		dev_err(dev, "unsupported input clock rate %u (expected %u)\n",
			clk_rate, IMX268_XCLK_FREQ);
		return -EINVAL;
	}

	v4l2_i2c_subdev_init(&imx268->sd, client, &imx268_subdev_ops);

	ret = imx268_power_on(dev);
	if (ret)
		return ret;

	ret = imx268_identify_module(imx268);
	if (ret)
		goto err_power_off;

	imx268->cur_mode = &imx268_modes[0];

	ret = imx268_init_controls(imx268);
	if (ret)
		goto err_power_off;

	imx268->sd.internal_ops = &imx268_internal_ops;
	imx268->sd.flags |= V4L2_SUBDEV_FL_HAS_DEVNODE;
	imx268->sd.entity.function = MEDIA_ENT_F_CAM_SENSOR;

	imx268->pad.flags = MEDIA_PAD_FL_SOURCE;
	ret = media_entity_pads_init(&imx268->sd.entity, 1, &imx268->pad);
	if (ret)
		goto err_ctrl_free;

	imx268->sd.state_lock = imx268->ctrl_handler.lock;
	ret = v4l2_subdev_init_finalize(&imx268->sd);
	if (ret)
		goto err_entity_cleanup;

	ret = v4l2_async_register_subdev_sensor(&imx268->sd);
	if (ret)
		goto err_subdev_cleanup;

	pm_runtime_set_active(dev);
	pm_runtime_enable(dev);
	pm_runtime_idle(dev);

	return 0;

err_subdev_cleanup:
	v4l2_subdev_cleanup(&imx268->sd);
err_entity_cleanup:
	media_entity_cleanup(&imx268->sd.entity);
err_ctrl_free:
	v4l2_ctrl_handler_free(&imx268->ctrl_handler);
err_power_off:
	imx268_power_off(dev);
	return ret;
}

static void imx268_remove(struct i2c_client *client)
{
	struct v4l2_subdev *sd = i2c_get_clientdata(client);
	struct imx268 *imx268 = to_imx268(sd);

	v4l2_async_unregister_subdev(sd);
	v4l2_subdev_cleanup(sd);
	media_entity_cleanup(&sd->entity);
	v4l2_ctrl_handler_free(&imx268->ctrl_handler);

	pm_runtime_disable(&client->dev);
	if (!pm_runtime_status_suspended(&client->dev))
		imx268_power_off(&client->dev);
	pm_runtime_set_suspended(&client->dev);
}

static const struct dev_pm_ops imx268_pm_ops = {
	SET_RUNTIME_PM_OPS(imx268_power_off, imx268_power_on, NULL)
};

static const struct of_device_id imx268_dt_ids[] = {
	{ .compatible = "sony,imx268" },
	{ }
};
MODULE_DEVICE_TABLE(of, imx268_dt_ids);

static struct i2c_driver imx268_i2c_driver = {
	.driver = {
		.name = "imx268",
		.pm = &imx268_pm_ops,
		.of_match_table = imx268_dt_ids,
	},
	.probe = imx268_probe,
	.remove = imx268_remove,
};

module_i2c_driver(imx268_i2c_driver);

MODULE_DESCRIPTION("Sony IMX268 8MP CMOS image sensor driver");
MODULE_LICENSE("GPL");
