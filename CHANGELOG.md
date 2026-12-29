# Changelog — Essential Phone PH-1 (`essential-mata`) Mainline Linux 6.12

All notable hardware bringup milestones, kernel patches, and Nura / postmarketOS packaging updates for the Essential Phone PH-1 (`msm8998` / Snapdragon 835) on Mainline Linux `6.12.123` LTS.

---

## `6.12.123-r29` — Revert VFE 4.8 `WR_BUFFER_CFG` & QoS/DS Regression (2026-12-29)
- **Fixed per-frame `VFE0: WM0 bus overflow (0x20000200)` camera regression** (Patch `0028`):
  - Reverted `WR_BUFFER_CFG` (`0x3`) in `vfe_wm_frame_based()` and `CAMSS_8998` `QoS`/`DS_CFG_16` overrides in `drivers/media/platform/qcom/camss/camss-vfe-4-8.c` (restoring mainline defaults while keeping the `VFE_0_IRQ_STATUS_1` `BUS_OVERFLOW` rate-limited log + mask-off guard in `vfe_isr()`).
  - Verified live smooth front `imx268` (`1936×1096`) and rear `imx258` preview in Phosh Snapshot.

## `6.12.123-r28` — Camera LED Flash / Flashlight (`pmi8998_flash`), NFC (`NXP PN80T`) & IMX268 `1936×1096` Fast Preview (2026-12-29)
- **Camera LED Flash / Flashlight (`pmi8998_flash`)** (Patch `0027`, `CONFIG_LEDS_QCOM_FLASH=m`, `CONFIG_V4L2_FLASH_LED_CLASS=m`):
  - Enabled dual-tone rear LED flash in `msm8998-essential-mata.dts`: `white:flash` (`led-sources = <2>`) and `yellow:flash` (`led-sources = <1>`), matching Essential PH-1's physical LED channels so Phosh's Torch toggle drives the cool-white LED.
  - Hardware-verified `/sys/class/leds/white:flash` and `/sys/class/leds/yellow:flash` with zero SPMI/flash errors.
- **NFC (`NXP PN80T` @ `blsp1_i2c6` `0x28`)** (Patch `0027`, `CONFIG_NFC_NXP_NCI_I2C=m`):
  - Enabled `nxp,nxp-nci-i2c` on `&blsp1_i2c6` with edge-rising `gpio92` IRQ and pinctrl.
  - Hardware-verified `nfc0`: `0` IRQs in `COLD` mode (zero IRQ storm), `NFC_CMD_DEV_UP` returned `0`, `PROTOCOLS=0x7e` (JEWEL | MIFARE | FELICA | ISO14443 | NFC_DEP | ISO14443_B), `NFC_CMD_DEV_DOWN` returned `0`, and `4` clean edge IRQs for the NCI handshake.
- **Front Camera `IMX268` `1936×1096` 2×2 Binned Fast-Preview Mode** (Patch `0027`):
  - Added `1936×1096` 2×2 binned mode in `drivers/media/i2c/imx268.c` for smoother CPU SoftISP preview (Cameras remain **Working (WIP)**).

## `v6.12.123-r27` — 183× DRAM BIMC Handoff Fix, 1 ms CPU Ramp, TSENS Thermal Zones & Camera WIP Fixes (2026-12-28)
- **183× DRAM bandwidth fix (`clk-smd-rpm.c`)** (Patch `0026`):
  - Clamped `QCOM_RPM_SMD_KEY_RATE` handoff vote to `INT_MAX / 1000` (kHz) so MSM8998 RPM firmware no longer overflows 32-bit Hz conversion and drops BIMC/DDR to the `19.2 MHz` XO floor (`50 MB/s` → `9.19 GB/s`).
- **100× faster CPU frequency ramp (`qcom-cpufreq-hw.c`)** (Patch `0026`):
  - Defaulted `policy->transition_delay_us` to `1 ms` (`USEC_PER_MSEC`) when the OPP table omits `transition-latency`, fixing `6.44 s` → `1 ms` `schedutil` frequency scaling latency.
- **SoC thermal monitoring (`CONFIG_QCOM_TSENS=y`)**:
  - Enabled Qualcomm TSENS (`21` hardware thermal zones across Silver/Gold CPU clusters, GPU, modem, and SoC) in `mata_6.12.config` and `config-postmarketos-qcom-msm8998.aarch64`.
- **Camera pipeline stability & orientation fixes (WIP)** (Patch `0026`):
  - `camss-vfe-4-8.c`: enabled 16-word RDI burst (`WR_BUFFER_CFG = 0x3`), programmed MSM8998 VFE QoS (`0xaaa9aaa9`) and DS (`0xcccc0011` / `0x40000103`) registers, and added `BUS_OVERFLOW` IRQ storm guard (rate-limited log + mask-off).
  - `camss-vfe.c` / `camss-vfe.h`: replaced manual `device_link_add`/`del` with PM-runtime refcounted `pm_runtime_resume_and_get()` / `pm_runtime_put_sync()` on `vfe->genpd`.
  - `msm8998-essential-mata.dts`: corrected sensor `rotation` metadata (`270` rear, `90` front).
  - `imx258.c`: added cold-boot power-up settle delay and I2C retry.
  - `ak7375.c`: powered `vio` before `vdd`, added resume I2C retry, and set `AK7371` hyperfocal default position to `200`.
  - Cameras remain **Working (WIP)** — functional in `libcamera` CPU SoftISP + PipeWire / Phosh Snapshot with ongoing image quality, exposure, color, and AF tuning.

## `6.12.123-r26` + `device-essential-mata 12-r2` — Camera Pipeline Fixes & CPU SoftISP Tuning (WIP) (2026-12-28)
- **Kernel camera driver fixes** (Patch `0025`):
  - `camss-vfe.c`: guard `!vfe->genpd_link` in `vfe_pm_domain_off()` to prevent a `NULL` pointer dereference on VFE teardown / camera switching.
  - `imx268.c`: fix front 8MP Bayer order (`MEDIA_BUS_FMT_SRGGB10_1X10`) and map linear Q4 `V4L2_CID_ANALOGUE_GAIN` (`16..256` = `1×..16×`) to Sony's inverse-linear gain register (`512 - 8192 / val`) so `libcamera` `IPASoftIsp` drives the full gain range accurately.
  - `imx258.c`: default `V4L2_CID_HFLIP` and `V4L2_CID_VFLIP` to `0` for upright rear camera orientation.
- **Userspace `device-essential-mata 12-r2` camera tuning**:
  - Forced `LIBCAMERA_SOFTISP_MODE=cpu` via WirePlumber drop-in (`10-mata-softisp.conf`) and `environment.d` (`50-mata-libcamera.conf`) to work around Adreno 540 `debayer_egl` black frames / VFE0 overflow in `libcamera v0.8.0`.
  - Added Sony 10-bit black-level (`4096`) SoftISP IPA tuning files (`/etc/libcamera/ipa/softisp/imx258.yaml` and `imx268.yaml`).
  - Camera image quality, exposure, color, and AF tuning remain **WIP**.

## `6.12.123-r25` — Rear ToF Laser Rangefinder (`ST VL53L0X`) (2026-12-27)
- **Enabled `ST VL53L0X` Time-of-Flight laser rangefinder** (Patch `0024`, `CONFIG_VL53L0X_I2C=m`):
  - Added `pm8998_l21` (`2.96 V`, parent `vdd_l13_l19_l21-supply = <&vreg_bob>`), `tlmm` pinctrl for `gpio126` (`RANGING_EN`) and `gpio26` (ToF IRQ), and `proximity@29` (`st,vl53l0x`) on `&blsp1_i2c2` in `msm8998-essential-mata.dts`.
  - Hardware-verified `/sys/bus/iio/devices/iio:device2` (`vl53l0x`, `msmgpio 26 Edge` IRQ firing on every sample) with live millimeter distance tracking (`20 mm` → `95 mm` → `134 mm` → `159 mm`).

## `6.12.123-r24` — Rear Camera VCM Lens Actuators (`Asahi Kasei AK7371`) (2026-12-25)
- **Added `AK7371` 10-bit VCM support in `drivers/media/i2c/ak7375.c`** (Patch `0023`, `CONFIG_VIDEO_AK7375=m`):
  - Wired both rear VCM actuators in `msm8998-essential-mata.dts`: `rear_rgb_vcm` (`0-000c`, `cam0_vaf_reg` GPIO 28, `cam0_vio_reg`) and `rear_mono_vcm` (`1-000f`, `cam1_vaf_reg` GPIO 30, `vreg_lvs1a_1p8`), linked via `lens-focus` phandles to both rear `imx258` cameras.
  - Verified live `V4L2_CID_FOCUS_ABSOLUTE` (`0..1023`) movement and readback on both `/dev/v4l-subdev18` (`ak7375 0-000c`) and `/dev/v4l-subdev20` (`ak7375 1-000f`).

## `device-essential-mata 12-r1` — SLPI Sensors & `mata-sensord` (`net.hadess.SensorProxy`) (2026-12-25)
- **Added open-source C sensor daemon [`mata-sensord.c`](tools/mata/mata-sensord.c)** + `mata-sensord.service`:
  - Extracts factory `/persist/sensors/sns.reg` **read-only** (`MS_RDONLY`) to `/var/lib/mata-sensord/sns.reg` on first boot (zero proprietary calibration blobs in git).
  - Serves Qualcomm `SNS_REG2_SVC` (`271`, v2) over raw Linux `AF_QIPCRTR` with the exact 100-entry `{size, offset, group_id}` registry layout, bringing up SLPI `SNS_SMGR_SVC` (`256`) with all 9 hardware sensors (`LSM6DSM` Accel/Gyro, `AK09915D` Mag, `BMP285` Baro, `TMG490X` Prox/ALS/RGB, Hall Effect) and 25 SAM algorithms.
  - Exposes `/net/hadess/SensorProxy` (`net.hadess.SensorProxy` + `/Compass`) via `sd-bus` (`libsystemd`), streaming Accelerometer (`10 Hz`, SAE→Android frame + hysteresis), Ambient Light (`2 Hz`, lux), and Proximity (`2 Hz`) on demand with automatic `NameOwnerChanged` claim cleanup.
  - Verified live on hardware with `monitor-sensor` (`orientation: normal`, `tilt: face-up`, `9–10 lux`, `near: 0`).

## `6.12.123-r23` — `s2idle`-Only System Power Collapse (`E3` `0x42000343`) & MPM Timer Fix (2026-12-25)
- **Added `s2idle`-only `SYSTEM_PD` (`E3` `0x42000343`, `notify-rpm`)** (Patch `0022`):
  - Added `qcom,s2idle-only` support (`GENPD_FLAG_RPM_ALWAYS_ON`) in `cpuidle-psci-domain.c` so `SYSTEM_PD` stays ON during runtime `cpuidle` (`C2D`/`C3`/`D4` safe) and powers off into `E3` (`0x42000343`) during `s2idle` suspend.
  - Wrote `0xffffffff` to vMPM `TIMER0`/`TIMER1` (`0x00`/`0x04`) in `irq-qcom-mpm.c` `mpm_pd_power_off()` so RPM wakes cleanly on armed MPM wake IRQs (PM8998 RTC, power/volume keys, USB).
  - Hardware-verified 10-second `rtcwake -m freeze` (`power-domain-system` `Usage = 1, Rejected = 0, fail = 0`).

## `6.12.123-r22` — Front 8MP Selfie Camera (`Sony IMX268`) (2026-12-25)
- **Added custom mainline V4L2 CCI driver [`drivers/media/i2c/imx268.c`](drivers/media/i2c/imx268.c)** (Patch `0021`):
  - Full 8MP 4K 16:9 (`3872×2192 @ 30.68 fps`, `349.5 MHz` MIPI link freq) and fast binned 16:9 (`1288×728 @ 90.83 fps`, `300 MHz` MIPI link freq) modes.
  - Wired `pm8998_l22` (`2.864 V` `VANA`), GPIO 9/65 fixed regulators (`VIO`/`VDIG`), `CAMSS_MCLK0_CLK` (`24 MHz`), `XCLR` reset (`GPIO 27`), and `camss` `csiphy2` `port@2` in `msm8998-essential-mata.dts`.
  - All 3 physical cameras (`imx258` rear 13MP RGB, `imx258` rear 13MP Mono, `imx268` front 8MP) verified live in `libcamera` + Adreno 540 GPU Software ISP + PipeWire / Phosh Snapshot.

## `6.12.123-r21` — MSM8998 CAMSS & Dual 13MP Rear Cameras (`Sony IMX258`) (2026-12-25)
- **Added `qcom,msm8998-camss` support** (Patch `0020`):
  - Wired 3× CSIPHY v5.01 Gen2, 4× CSID 4.7, ISPIF v3.0, 2× VFE 4.8, and `mmss_smmu` SIDs (`0xc00..0xc03`) in `qcom-camss` and `msm8998.dtsi`.
  - Fixed `camss->ispif` allocation in `camss.c` to check `camss->res->ispif_res`.
  - Fixed missing `.mnd_width = 8` on `mclk0..3_clk_src` and `24 MHz` MCLK divider entry in `mmcc-msm8998.c`.
  - Added optional `reset-gpios` (`XCLR`) handling to `drivers/media/i2c/imx258.c`.
  - Enabled `CONFIG_I2C_QCOM_CCI=y`, `CONFIG_VIDEO_IMX258=m`, and `CONFIG_UDMABUF=y` for Adreno 540 (`FD540`) GPU-accelerated `libcamera` Software ISP debayering.
  - Verified live `59 fps` raw (`1048×780`), `30.17 fps` full 13MP (`4208×3120`), and `30.14 fps` `1920×1080` GPU-debayered sRGB capture.

## `v6.12.123-r20` — PMI8998 Charger, Fast Charging & First Flashable Release Bundle (2026-12-25)
- **Published GitHub Release [`v6.12.123-r20`](https://github.com/SUPERBEAK/Linux-6.1.2.123-Essential-Phone-MATA/releases/tag/v6.12.123-r20)** (`nura-phosh-essential-mata-6.12.123-r20.tar.xz` with `boot_a` + `system_a` flashable images and automated `flash_mata.sh`).
- **Enabled `pmi8998_charger` (`qcom_smbx` + `pmi8998_rradc`)** (Patch `0019`):
  - Wired Essential PH-1 `simple-battery` (`3040 mAh`, `3.4–4.4 V`, `2.5 A` FCC, `63 mA` termination).
  - Added USB-C `TYPE_C_STATUS_1` Rp (`1.5 A` / `3.0 A`) current-limit detection and `IRQF_SHARED` `"usb-plugin"` wake IRQ alongside `pmi8998_fg`.
  - Verified live `/sys/class/power_supply/pmi8998-charger/` (`usbin_v`, `usbin_i`, `USB_TYPE`) and UPower `line_power` + `time to full`.

## `6.12.123-r19` — Simultaneous 2.36 GHz OSM DVFS + PSCI OSI `C2D`/`C3`/`D4` L2 Cluster Collapse (2026-12-25)
- **Fixed multi-PD `"cprh"` lookup in `qcom-cpufreq-hw.c`** (Patch `0018`):
  - Resolved `"cprh"` by name in `power-domain-names` so `17914800.cpufreq_hw` (`200 MHz` OSM DVFS) probes cleanly alongside PSCI OSI CPU/Cluster PM domains (`CPU_PD0..7` → `CLUSTER_0/1_PD`).
  - Added `ufshcd_pm_qos_exit()` for `qcom,msm8998-ufshc` to eliminate permanent `0 µs` `cpu_latency_qos` clamp after UFS suspend/resume.
  - Verified simultaneous `1.90`/`2.36 GHz` DVFS + ~97% Silver/Gold `D4` (`0x41000043`) L2 cluster collapse residency + clean `s2idle` (`rtcwake -m freeze`, `fail: 0`).

## `6.12.123-r17` / `r18` — System Suspend (`s2idle`), MPM Wakeup & UFS PowerDown (2026-12-25)
- **Added MSM8998 Always-On MPM wakeup interrupt controller (`apss_mpm@7781b8`)** (Patch `0017`):
  - Wired MPM wakeup parent to `spmi_bus` (PM8998 `pwrkey`/`rtc`/`gpio-keys`), `usb3`, and `tlmm`.
  - Switched PSCI CPU/Cluster PM domains to OS-Initiated (`OSI`) mode and defaulted `qcom,msm8998-ufshc` suspend to `UFS_PM_LVL_5` (clean cold-PHY re-link without `LINERESET` `pa_err`).
  - Enabled `CONFIG_SUSPEND=y`, `CONFIG_PM_WAKELOCKS=y`, `CONFIG_FW_CACHE=y`, `CONFIG_QCOM_MPM=y`, and Waydroid (`1.6.3`) Android app compatibility.

## `6.12.123-r16` — Real Hardware 2.36 GHz CPU DVFS & UFS Stability (2026-12-24)
- **Fixed MSM8998 `SAW4` AVS + `CPR3` + `200 MHz` OSM DVFS** (Patch `0016`):
  - Added L2 `SAW4` AVS nodes (`17812000`/`17912000`) + `spm.c` zero-seq guard, configured `200 MHz` `osm_clk_src`, fixed `SEQ_REG1` `apm_vc` & `per_core_dcvs` guard — achieving real `1.90 GHz` silver / `2.36 GHz` gold (`7.98×` CPU speedup, `8.47 GB/s` RAM `memcpy`).
  - Disabled broken UFS auto-Hibern8 / runtime-PM autosuspend in `ufs-qcom.c`, eliminating 5.6s UFS `host_reset` freezes (`194.1 MB/s` writes).

## `6.12.123-r11` – `r15` — Haptics, Wi-Fi Stability, MPSS Modem, SIM & 4G LTE Data/SMS (2026-12-24)
- **Haptics (`pmi8998_haptics`)** (Patch `0015`): Ported `qcom-pmi8998-haptics` (`4255 µs` LRA, `/dev/input/event0`, `FF_RUMBLE` + `feedbackd`).
- **Wi-Fi (`WCN3990` / `ath10k_snoc`)** (Patch `0014`): Fixed `wlan_process` crash on STA disconnect/radio toggle (junk-key `DISABLE_KEY`, `VDEV_STOP` before `PEER_DELETE`, post-`VDEV_DOWN` `txbf` guard).
- **4G LTE Cellular Data & SMS (`IPA v3.1` / `GSI v1.x`)** (Patches `0012`–`0013`): Fixed IPA filter-table init + `IPA_CMD_HDR_INIT_SYSTEM` SMMU fault, GSI `WRR_WEIGHT = 1` RE arbiter starvation, and IPA `< v4.0` `pm_runtime_forbid` deadlock; added `libmata-qmi-uim-fix.so` (`card_state = 0x4e` → `PRESENT`) for cold-boot Verizon SIM detection and dual-stack IPv4/IPv6 LTE data + SMS.
- **MPSS Modem & Wi-Fi XPU Fix** (Patch `0011`): Assigned 8 MB factory RF/NV carveout `essential_nv` (`0xa0000000`) to `QCOM_SCM_VMID_MSS_MSA`.

## `6.12.123-r1` – `r10` — Initial Mainline 6.12 LTS Bringup & Nura Phosh (2026-12-22 – 2026-12-24)
- **Top-Bezel RGB Notification LED (`pmi8998_lpg`)** (Patch `0010`) & private SMEM crash-reason fallback (Patch `0009`).
- **Speaker Audio (`ADSP APR` + `TFA9891` + ALSA UCM2 + PipeWire)** (Patch `0008`).
- **Bluetooth (`WCN3990` `hci0`) & ADSP/IPA base enablement** (Patch `0007`).
- **Battery Fuel Gauge (`pmi8998_fg`) & Native `1312×2560` Display Offset (+64 px)** (Patch `0005`) + `CPR3`/OSM base port (Patch `0006`) + UFS `vdd-hba` devfreq fix (Patch `0004`).
- **Adreno 540 GPU (`PM8005 S1` `VDD_GFX`, Mesa `FD540`)** (Patch `0003`).
- **Touchscreen (`QTC800S` via SLPI FastRPC `VMID_SSC_Q6 = 38` + `mata-touchd` `/dev/uinput` daemon)** (Patch `0002`).
- **`1440×2560 @ 60 Hz` DSC Display (`NT35597`), DPU 3.0 fixes, WLED Backlight, UFS & USB-C NCM** (Patch `0001`).
- **Full `pmaports` packaging** (`linux-postmarketos-qcom-msm8998`, `device-essential-mata`, `soc-qcom-msm8998`, `firmware-essential-mata` with 99 blobs) running Nura Phosh (`systemd-edge`) on `slot_a`.
