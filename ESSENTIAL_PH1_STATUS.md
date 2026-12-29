# Essential Phone PH-1 (`essential-mata`) — Mainline Linux 6.12.123 Status

**Device:** Essential Phone PH-1 (`essential-mata`, Qualcomm Snapdragon 835 / `msm8998`)  
**Kernel:** Mainline Linux `6.12.123` LTS (`arch/arm64/boot/dts/qcom/msm8998-essential-mata.dts`)  
**Userspace:** Nura / postmarketOS `systemd-edge` (Phosh) on `slot_a`  
**Last Verified on Hardware:** 2026-12-29  
**Kernel Config:** [`arch/arm64/configs/mata_6.12.config`](arch/arm64/configs/mata_6.12.config)  
**Device Tree:** [`arch/arm64/boot/dts/qcom/msm8998-essential-mata.dts`](arch/arm64/boot/dts/qcom/msm8998-essential-mata.dts)  
**Userspace & Nura Packaging:** [`tools/mata/`](tools/mata/) (`mata-touchd.c`, `mata-qmi-uim-fix.c`, `pmaports/`)  
**Bringup Plan & Hardware Map:** [`MASTER_PLAN.md`](MASTER_PLAN.md) · [`MATA_HARDWARE_MAP.md`](MATA_HARDWARE_MAP.md) · [`CHANGELOG.md`](CHANGELOG.md)

---

## Confirmed Working Hardware & Subsystems

| Subsystem | Status | Implementation / Verification Notes |
| :--- | :--- | :--- |
| **Display (Panel + Backlight)** | **Working** | Native `1312×2560 @ 60 Hz` visible area (`1440×2560` DSC over DSI0, Novatek `NT35597`, DPU `+64 px` active-area offset, `pmi8998_wled` backlight, Phosh teardrop notch cutout) |
| **GPU (3D Acceleration)** | **Working** | Adreno 540 (`FD540`, OpenGL ES 3.1 on Mesa, `PM8005 S1` `VDD_GFX` supply, ZAP shader loaded) |
| **Touchscreen + Sleep/Wake** | **Working** | Qualcomm `QTC800S` via SLPI FastRPC (`VMID_SSC_Q6 = 38`) + userspace `/dev/uinput` daemon `mata-touchd` (native in-process DRM `dpms` `UTF_Stop`/`UTF_Start` recovery + `CLOCK_BOOTTIME` system-suspend resync) |
| **Haptics (Vibration Motor)** | **Working** | `pmi8998_haptics` (`qcom-pmi8998-haptics`, `4255 µs` LRA on `/dev/input/event0`, `FF_RUMBLE` + `feedbackd` verified live) |
| **UFS Internal Storage** | **Working** | All 6 UFS LUNs (`/dev/sda`–`/dev/sdf`), clean `e2fsck` ext4 rootfs on `slot_a` (`system_a`), GPT `successful_boot` flag set, broken UFS auto-Hibern8 / runtime-PM autosuspend disabled in `ufs-qcom` (`0` `host_reset` stalls, `194.1 MB/s` writes, `UFS_PM_LVL_5` clean PowerDown across system suspend) |
| **USB-C Gadget (NCM / SSH)** | **Working** | `a800000.dwc3` peripheral mode, USB NCM Ethernet (`172.16.42.1`) + SSH (clean suspend/resume re-enumeration) |
| **CPU Frequency Scaling, DRAM Bandwidth & Thermal** | **Working** | MSM8998 `SAW4` AVS (`17812000`/`17912000`) + `CPR3` + `qcom-cpufreq-hw-8998` OSM (`200 MHz` `osm_clk_src`, `300 MHz` idle up to real `1.90 GHz` silver / `2.36 GHz` gold, `1 ms` `schedutil` ramp down from `6.44 s`), `clk-smd-rpm` `INT_MAX / 1000` BIMC/DDR handoff fix (`50 MB/s` → `9.19 GB/s` DRAM bandwidth, 183× speedup), and `CONFIG_QCOM_TSENS=y` (`21` SoC thermal zones) |
| **System Suspend (`s2idle`) & Deep CPU/L2/System Idle (`C2D`/`C3`/`D4`/`E3`)** | **Working** | `CONFIG_SUSPEND=y`, `CONFIG_PM_WAKELOCKS=y`, `CONFIG_FW_CACHE=y`, `CONFIG_QCOM_MPM=y` + MSM8998 MPM wakeup controller (`apss_mpm@7781b8` with `TIMER0`/`TIMER1 = 0xffffffff` → `spmi_bus` PM8998 `pwrkey`/`rtc`/`gpio-keys`, `usb3`, `tlmm`) + PSCI OS-Initiated (`OSI`) per-core `C2D`/`C3` (`0x40000003`), Silver+Gold L2 cluster collapse `D4` (`0x41000043`, ~97% idle residency with `200 MHz` OSM DVFS active), and `s2idle`-only `SYSTEM_PD` `E3` (`0x42000343`, `notify-rpm`, `GENPD_FLAG_RPM_ALWAYS_ON`) + `UFS_PM_LVL_5` + `ufshcd_pm_qos_exit`; verified `fail: 0` |
| **Battery Fuel Gauge & Charger** | **Working** | `pmi8998_fg` (`qcom_fg` `/sys/class/power_supply/bms`) + `pmi8998_charger` (`qcom_smbx` `/sys/class/power_supply/pmi8998-charger`, `4.4 V` FV, `2.5 A` FCC, APSD SDP/CDP/DCP + USB-C Rp `1.5 A`/`3.0 A` detection, `pmi8998_rradc` live `usbin_v`/`usbin_i`, shared `usb-plugin` wake IRQ, UPower `line_power` + `time to full`) |
| **Speaker Audio** | **Working** | ADSP APR (`q6afe`/`q6asm`/`q6adm`/`q6routing`) → `QUATERNARY_MI2S_RX` → `TFA9891` amp + ALSA UCM2 + PipeWire |
| **Bluetooth** | **Working** | `WCN3990` (`hci0` `UP RUNNING`, `qca/crbtfw21.tlv` + `qca/crnv21.bin`) |
| **Wi-Fi (2.4 GHz & 5 GHz)** | **Working** | `WCN3990` (`ath10k_snoc` `wlan0`, 802.11ac 2.4/5 GHz, verified DHCP + HTTPS + clean disconnect/toggle & seamless handover to 4G LTE) |
| **MPSS Cellular Modem** | **Working** | `4080000.remoteproc` boots cleanly with zero crashes after assigning `essential_nv` (`0xa0000000`, 8 MB) to `QCOM_SCM_VMID_MSS_MSA` |
| **SIM Card Slot** | **Working** | Active physical Verizon SIM (`311-480`) detected on cold boot (`/org/freedesktop/ModemManager1/SIM/0`, IMSI/ICCID/own number) via `libmata-qmi-uim-fix.so` (`card_state = 0x4e` → `PRESENT`) |
| **4G LTE Cellular Data** | **Working** | Dual-stack IPv4 & IPv6 on `rmnet_ipa0` / `qmapmux0.1` (`apn=vzwinternet`) auto-connects on cold boot; verified `0%` packet loss (`58 ms` IPv4 / `64 ms` IPv6) and pure-LTE TLS 1.3 HTTPS (`https://one.one.one.one/cdn-cgi/trace`) |
| **SMS** | **Working** | Confirmed working over Verizon 4G LTE on live hardware |
| **Top-Bezel RGB Notification LED** | **Working** | `pmi8998_lpg` (`/sys/class/leds/rgb:status`, channels 3/4/5 = Blue/Green/Red) |
| **Physical Buttons** | **Working** | Power (`pm8998_pon` `pwrkey`, wakeup-enabled) + Volume Up/Down (`gpio-keys`, wakeup-enabled) |
| **Cameras (Rear 13MP RGB + 13MP Mono + Front 8MP Selfie + Rear VCM Focus)** | **Working (WIP)** | `qcom,msm8998-camss` (3× CSIPHY v5.01 Gen2, 4× CSID 4.7, ISPIF v3.0, 2× VFE 4.8 with `BUS_OVERFLOW` IRQ guard & PM-runtime refcounted GDSC + `mmss_smmu` SIDs `0xc00..0xc03`) + CCI I2C + dual rear Sony `imx258` (`0-001a` RGB + `1-0010` Mono, `rotation = <270>`, cold-boot settle/retry, upright default flip) + dual rear Asahi Kasei `AK7371` 10-bit VCM lens actuators (`0-000c` RGB / GPIO 28 + `1-000f` Mono / GPIO 30 via `ak7375`, `vio`-before-`vdd`, hyperfocal default `200`, `V4L2_CID_FOCUS_ABSOLUTE` `0..1023`) + custom mainline `imx268` front 8MP selfie driver (`1-001a`, `0x0268`, `rotation = <90>`, `SRGGB10`, linear Q4→Sony gain mapping, `1936×1096` 2×2 binned fast-preview mode); functional in `libcamera` + CPU Software ISP (`LIBCAMERA_SOFTISP_MODE=cpu`, Sony `4096` black-level tuning in `imx258.yaml`/`imx268.yaml`) + PipeWire / Phosh Snapshot — ongoing image quality, exposure, color, and AF tuning |
| **Camera LED Flash / Flashlight (`pmi8998_flash`)** | **Working** | Mainline `leds-qcom-flash` (`CONFIG_LEDS_QCOM_FLASH=m`, `CONFIG_V4L2_FLASH_LED_CLASS=m`) with dual-tone rear LEDs `/sys/class/leds/white:flash` (`led-sources = <2>`, Phosh Torch toggle) and `/sys/class/leds/yellow:flash` (`led-sources = <1>`) |
| **NFC (`NXP PN80T`)** | **Working** | Mainline `nxp-nci_i2c` (`CONFIG_NFC_NXP_NCI_I2C=m`) on `&blsp1_i2c6` (`0x28`, `gpio92` edge-rising IRQ), hardware-verified `nfc0` (`NFC_CMD_DEV_UP=0`, `PROTOCOLS=0x7e` JEWEL/MIFARE/FELICA/ISO14443/NFC_DEP/ISO14443_B, `0` IRQs in COLD mode, `4` clean NCI handshake IRQs) |
| **SLPI Sensors (Accel, Light, Proximity + Gyro/Mag/Baro)** | **Working** | Open-source C daemon `mata-sensord` serves Qualcomm `SNS_REG2_SVC` (`271`, v2) over Linux `AF_QIPCRTR` using factory read-only `/persist/sensors/sns.reg` (cached at `/var/lib/mata-sensord/sns.reg`), brings up SLPI `SNS_SMGR` (`256`) with all 9 hardware sensors (`LSM6DSM` Accel/Gyro, `AK09915D` Mag, `BMP285` Baro, `TMG490X` Prox/ALS/RGB, Hall Effect) + 25 SAM algorithms, and exposes `net.hadess.SensorProxy` via `sd-bus` (`monitor-sensor`, Phosh auto-rotate, auto-brightness & proximity verified live) |
| **ToF Laser Rangefinder (`ST VL53L0X`)** | **Working** | Mainline `drivers/iio/proximity/vl53l0x-i2c.c` (`CONFIG_VL53L0X_I2C=m`) wired on `&blsp1_i2c2` (`0x29`, `pm8998_l21` `2.96 V`, `gpio126` `RANGING_EN`, `gpio26` edge-falling IRQ), live millimeter distance verified in `/sys/bus/iio/devices/iio:device*/in_distance_raw` |
| **Android App Layer (Waydroid)** | **Working** | `waydroid 1.6.3` initialized on Nura (`LineageOS 20.0` arm64 VANILLA + MAINLINE vendor, on-demand `waydroid-container.service`, `CONFIG_ANDROID_BINDER_IPC=y` + `CONFIG_PM_WAKELOCKS=y` + Adreno 540 Mesa GLES) |

---

## Known Issues & Remaining Bringup Items

- **RPM `vlow`/`vmin` Standby Tuning:**
  - Per-core `C2D`/`C3`, Silver & Gold L2 collapse `D4`, and `s2idle`-only system-wide `E3` (`0x42000343` `notify-rpm` + MPM `TIMER0`/`TIMER1 = 0xffffffff`) are all active and verified (`fail: 0`). Full RPM `vlow`/`vmin` XO shutdown requires auditing remaining active-on-boot clocks/domains (`clk_ignore_unused`/`pd_ignore_unused`) and testing unplugged from USB-C.
- **Wi-Fi WoWLAN in `s2idle`:** By default (when WoWLAN triggers are not configured in userspace), `cfg80211` cleanly disconnects `wlan0` on suspend and `NetworkManager` re-associates within ~2.6s on resume; WCN3990 firmware advertises `wowlan` capability if connected standby is desired.
- **Not Yet Brought Up / Verified:**
  - Voice calls / VoLTE earpiece & microphone audio routing (ADSP VoiceMMode / SLIMbus / earpiece & mic paths)
  - USB-C PD 9V/12V negotiation & OTG host VBUS boost (`pmi8998_pdphy` @ `0x1700` + parallel charger/OTG boost `smb1381`; 5V USB-C up to `3.0 A` Rp / `2.5 A` FCC fast charging works via `pmi8998_charger`)
  - Fingerprint sensor (`FPC1020`), 60 GHz Click accessory port (Note: `AK7371` rear VCM hardware focus and `VL53L0X` ToF laser rangefinder both work in Linux; automatic CDAF/laser AF integration awaits `libcamera` SoftISP AF support)

---

## Kernel Patch Series (`6.12.123`)

1. `0001` — `1440×2560 @ 60 Hz` DSC display (`NT35597`), DPU 3.0 fixes, WLED backlight, TFA9891 codec, UFS built-in
2. `0002` — SLPI remoteproc & FastRPC (`VMID_SSC_Q6 = 38`, 32-bit DMA fixes) for `QTC800S` touchscreen
3. `0003` — Adreno 540 GPU (`PM8005 S1` `VDD_GFX`) & NT35597 cold-boot auto-wake
4. `0004` — UFS `vdd-hba` devfreq reset fix
5. `0005` — `qcom_fg` battery fuel gauge & DPU `+64 px` active-area offset (`1312×2560`)
6. `0006` — MSM8998 `CPR3` & `qcom-cpufreq-hw-8998` OSM CPU frequency scaling
7. `0007` — ADSP, IPA, WFI-only `cpuidle`, and WCN3990 PM8998 parent supplies (`s3`/`s7`)
8. `0008` — ADSP APR audio (`q6afe`/`q6asm`/`q6adm`/`q6routing`) & `TFA9891` speaker soundcard
9. `0009` — `qcom_q6v5`: fall back to private SMEM partitions for crash reason
10. `0010` — `pmi8998_lpg` top-bezel RGB notification LED
11. `0011` — Assign `essential_nv` (`0xa0000000`) to `QCOM_SCM_VMID_MSS_MSA` (fixes MPSS modem & Wi-Fi)
12. `0012` — IPA v3.1 filter-table zero-rule init, ep9 filter flag, and `IPA_CMD_HDR_INIT_SYSTEM` (fixes `16c0000.iommu` `0x38` SMMU fault)
13. `0013` — IPA v3.1 / GSI v1.x `CH_C_QOS.WRR_WEIGHT = 1` (fixes RE arbiter starvation after 1st TRE) & `pm_runtime_forbid` on IPA `< v4.0` (fixes `SUSPEND_EN` vs `ipa_isr_thread` deadlock)
14. `0014` — `ath10k`: fix WCN3990 `wlan_process` crash on STA disconnect/radio toggle (junk-key pairwise `DISABLE_KEY`, `VDEV_STOP` before `PEER_DELETE`, skip post-`VDEV_DOWN` `txbf` recalc)
15. `0015` — Port `qcom-pmi8998-haptics` driver and enable PMI8998 LRA haptics (`4255 µs`)
16. `0016` — Fix MSM8998 real hardware CPU DVFS (`1.90` / `2.36 GHz`: add L2 `SAW4` AVS `17812000`/`17912000` DT nodes + `spm.c` zero-seq guard, configure `200 MHz` `osm_clk_src` + keep `hmss_gpll0_clk_src` & `gcc_hmss_ahb_clk` enabled, fix `SEQ_REG1` `apm_vc` & `per_core_dcvs` guard) and disable broken UFS auto-Hibern8 / runtime-PM autosuspend (`0` `host_reset` freezes)
17. `0017` — Add MSM8998 Always-On MPM wakeup interrupt controller (`apss_mpm@7781b8` for `spmi_bus`, `usb3`, `tlmm`), switch PSCI CPU/Cluster PM domains to OS-Initiated (`OSI`) mode (`0x41000043` `C3+D4`), and default `qcom,msm8998-ufshc` system suspend to `UFS_PM_LVL_5` (`s2idle` PowerDown + clean cold-PHY re-link)
18. `0018` — Fix `qcom-cpufreq-hw` multi-PM-domain `"cprh"` lookup (enabling simultaneous `1.90`/`2.36 GHz` `200 MHz` OSM DVFS + PSCI OSI `C2D`/`C3`/`D4` L2 cluster power collapse at boot) and disable `ufshcd` `0 µs` `cpu_latency_qos` clamp on `qcom,msm8998-ufshc`
19. `0019` — Enable `pmi8998_charger` (`qcom_smbx` built-in with `pmi8998_rradc`) + `simple-battery` (`3040 mAh`, `4.4 V` FV, `2.5 A` FCC), USB-C Rp `1.5 A`/`3.0 A` current-limit detection, and `IRQF_SHARED` `"usb-plugin"` wake IRQ alongside `pmi8998_fg`
20. `0020` — Add `qcom,msm8998-camss` (3× CSIPHY v5.01 Gen2, 4× CSID 4.7, ISPIF v3.0, 2× VFE 4.8 + `ispif_res` allocation fix), fix `mmcc-msm8998` `mclk0..3` `.mnd_width = 8` (`24 MHz`), add `reset-gpios` to `imx258`, wire CCI + dual rear 13MP `imx258` (RGB + Mono) in DT, and enable `CONFIG_UDMABUF=y` for GPU-accelerated `libcamera` SoftISP
21. `0021` — Add Sony `imx268` 8MP front selfie camera V4L2 CCI driver (`drivers/media/i2c/imx268.c`, `3872×2192 @ 30 fps` + `1288×728 @ 90 fps`) and wire `vreg_l22a_2p864`, GPIO 9/65 regulators, `MCLK0`, and `csiphy2` `port@2` in `msm8998-essential-mata.dts`
22. `0022` — Add `s2idle`-only `SYSTEM_PD` `E3` (`0x42000343`, `notify-rpm`) via `GENPD_FLAG_RPM_ALWAYS_ON` (`qcom,s2idle-only`) and disable stale MPM `TIMER0`/`TIMER1` (`0xffffffff`) in `irq-qcom-mpm.c`
23. `0023` — Add Asahi Kasei `AK7371` 10-bit VCM support (`shift_pos=6`, `0..1023`) to `drivers/media/i2c/ak7375.c` and wire dual rear VCM actuators (`0-000c` RGB / GPIO 28 + `1-000f` Mono / GPIO 30) with `lens-focus` phandles in `msm8998-essential-mata.dts` (`CONFIG_VIDEO_AK7375=m`)
24. `0024` — Enable ST `VL53L0X` ToF laser rangefinder (`proximity@29` on `&blsp1_i2c2`, `pm8998_l21` `2.96 V`, `gpio126` `RANGING_EN`, `gpio26` edge-falling IRQ) in `msm8998-essential-mata.dts` (`CONFIG_VL53L0X_I2C=m`)
25. `0025` — Fix `camss-vfe` `genpd_link` `NULL` dereference in `vfe_pm_domain_off()`, fix `imx268` Bayer order (`SRGGB10`) & linear Q4→Sony inverse-linear analog gain mapping (`1×..16×`), and default `imx258` `HFLIP`/`VFLIP` to `0`
26. `0026` — Fix `clk-smd-rpm` BIMC/DDR `QCOM_RPM_SMD_KEY_RATE` handoff overflow (`INT_MAX / 1000`, `50 MB/s` → `9.19 GB/s`), fix `qcom-cpufreq-hw` `1 ms` `transition_delay_us` (`6.44 s` → `1 ms` ramp), enable `CONFIG_QCOM_TSENS=y` (`21` thermal zones), and apply Camera WIP fixes (VFE 4.8 16-word RDI burst, MSM8998 QoS/DS, `BUS_OVERFLOW` IRQ guard, PM-runtime refcounted VFE GDSC, DTS `270`/`90` rotations, `imx258` cold-boot settle/retry, `ak7375` `vio`-before-`vdd` + hyperfocal default `200`)
27. `0027` — Enable `pmi8998_flash` dual-tone rear camera LED flash / flashlight (`white:flash` `<2>` + `yellow:flash` `<1>`, `CONFIG_LEDS_QCOM_FLASH=m`, `CONFIG_V4L2_FLASH_LED_CLASS=m`), enable `NXP PN80T` NFC (`nxp,nxp-nci-i2c` on `&blsp1_i2c6` `0x28`, `gpio92` edge-rising IRQ), and add `1936×1096` 2×2 binned fast-preview mode to `imx268.c`
28. `0028` — Revert VFE 4.8 `WR_BUFFER_CFG` (`0x3`) and `CAMSS_8998` `QoS`/`DS_CFG_16` overrides in `camss-vfe-4-8.c` (keeping `BUS_OVERFLOW` IRQ storm guard), fixing per-frame WM0 bus overflow (`0x20000200`) and restoring smooth `imx268` `1936×1096` / `imx258` preview
