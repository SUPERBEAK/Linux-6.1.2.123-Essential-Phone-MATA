# Essential Phone PH-1 (`essential-mata`) — Master Plan & Progress

**Goal:** Bring up mainline Linux and a modern postmarketOS (Nura) port on the Essential Phone PH-1 (`essential-mata`, Qualcomm Snapdragon 835 / `msm8998`).

**Reference Docs:**
- Hardware & DTS Map: [MATA_HARDWARE_MAP.md](MATA_HARDWARE_MAP.md)

---

## Workspace Inventory

| Asset | Path | Status |
| :--- | :--- | :--- |
| Android Device Tree | `device_essential_mata` | Cloned |
| Downstream Kernel (`lineage-22.2`) | `android_kernel_essential_msm8998` | Cloned (`--depth 1`) |
| postmarketOS `pmaports` (Nura) | `pmaports` | Cloned (`--depth 1`, `d233b3c`) |
| Vendor Firmware Blobs (`QQ1A.200105.088`) | `vendor/firmware` | Extracted & SHA-256 verified |
| Modem / DSP / BT Blobs (`QQ1A.200105.032`) | `firmware` | Extracted & SHA-256 verified |
| Hardware Map | [MATA_HARDWARE_MAP.md](MATA_HARDWARE_MAP.md) | Complete |

---

## Phases & Checklist

### Phase 0: Reconnaissance & Asset Gathering — `DONE`
- [x] Clone `EssentialOpenSource/device_essential_mata`
- [x] Download, verify, and unpack Android 11-ready vendor image (`vendor-QQ1A.200105.088.img`)
- [x] Download, verify, and unpack factory `modem`, `dsp`, and `bluetooth` partitions (`PH1-Images-QQ1A.200105.032.zip`)
- [x] Clone `LineageOS/android_kernel_essential_msm8998` (`lineage-22.2`)
- [x] Clone latest `pmaports` from `gitlab.nura.eco` and inspect archived `essential-mata` port
- [x] Map hardware subsystems and mainline readiness in [MATA_HARDWARE_MAP.md](MATA_HARDWARE_MAP.md)

### Phase 1: Mainline Kernel Bootstrap & USB-SSH Boot — `DONE` 🎉
- [x] Clone mainline Linux (`msm8998-mainline/linux` into `linux-msm8998/`, Linux `6.1.0-rc3`)
- [x] Draft `arch/arm64/boot/dts/qcom/msm8998-essential-mata.dts` (based on `msm8998-mtp.dts` + `msm8998-mata.dtsi`)
  - [x] Configure `clk_ignore_unused`, UFS (`1da4000.ufshc`), USB (`a800000.dwc3` peripheral mode + `usb3phy`), `pm8998`/`pmi8998`, `gpio-keys`, `ramoops@a0800000`, `tlmm` reserved GPIOs `<0 4>, <81 4>`, `qcom,pshold` (`restart@10ac000`)
  - [x] Compile `msm8998-essential-mata.dtb` cleanly
- [x] Cross-compile `Image.gz` and append `msm8998-essential-mata.dtb` (`Image.gz-dtb`)
- [x] Pack `boot.img` with minimal embedded initramfs (USB ECM gadget `172.16.42.1/24` + `udhcpd` + `nc -l -p 2323 -e /bin/sh`, saved as `boot_phase1_working.img`)
- [x] Boot on PH-1 (`boot_a` via `fastboot flash boot_a` + `fastboot continue`) and confirm live root shell over USB Ethernet (`172.16.42.1:2323`, `0.078 ms` ping, `Linux (none) 6.1.0-rc3 aarch64`, 1,177-line live `dmesg` saved to `mainline_live_boot.log`)

### Phase 2: Display, Backlight & GPU — `DONE` 🎉
- [x] Verified mainline `linux-msm8998` / `6.12.123` includes `drivers/gpu/drm/panel/panel-truly-nt35597.c` (Novatek NT35597)
- [x] Enabled `CONFIG_DRM_MSM=y` and `CONFIG_DRM_PANEL_TRULY_NT35597_WQXGA=y`; wired `&mdss`, `&mdss_mdp`, `&mdss_dsi0`, `&mdss_dsi0_phy`, and `panel@0` (`vdda`=`l2`, `vdispp`=`&lab`, `vdispn`=`&ibb`, `reset-gpios`=`94` `GPIO_ACTIVE_LOW`, `mode-gpios`=`10`)
- [x] Fixed DPU 3.0 (`dpu_3_0_msm8998.h`), `MDP_DISP_INTF_SEL`, `dpu_hw_ctl.c` flush bits, `dsi_host.c` `slice_per_pkt = 2` + `mdss_byte0_intf_clk` halving bug, and NT35597 cold-boot `LAB`/`IBB` auto-wake power-cycle
- [x] Wired `pmi8998_wled` backlight in DTS — **`/sys/class/backlight/backlight` live!**
- [x] **UFS storage LIVE!** All 6 UFS LUNs (`/dev/sda`–`/dev/sdf`) built-in on `6.12.123`
- [x] **Verified `1440×2560 @ 60 Hz` DSC display + cold-boot auto-wake `fbcon` console live on hardware!**
- [x] **Adreno 540 GPU (`5000000.gpu` / `5040000.iommu` / `PM8005 S1` `VDD_GFX`) LIVE!** Verified `/dev/dri/card0` + `/dev/dri/renderD128` loading `a530_pm4.fw`, `a530_pfp.fw`, `a540_gpmu.fw2`, and `a540_zap.mdt` with zero errors

### Phase 3: Touchscreen Bringup (`QTC800S` via SLPI FastRPC) — `DONE` 🎉
- [x] Identified physical touch AFE behind `qcom,hbtp-input`: **Qualcomm QTC800S** wired to **SLPI `SSC_BLSP_QUP1` (`SSC_GPIO 4..7`)** + TLMM `GPIO 89` (`TS_RESET_N`) + `GPIO 125` (`TS_INT_N`), powered by `pm8998_l28` (3.008V) + `pm8998_l6` (1.808V)
- [x] Enabled `&remoteproc_slpi` (`slpi_v2.mdt`) + `fastrpc` (`sdsp`, 16 MB `fastrpc_mem` `no-map` pool) in `msm8998-essential-mata.dts` and fixed 4 `drivers/misc/fastrpc.c` bugs for MSM8998 (`VMID_SSC_Q6 = 38`, 32-bit DMA mask before reserved-mem init, `rpdev->dev` buffer alloc, `DMA_ATTR_SKIP_CPU_SYNC`)
- [x] Built open-source static aarch64 `/dev/uinput` multitouch daemon [mata-touchd](tools/mata/mata-touchd.c) linked against Qualcomm's open-source `libsdsprpc.a`
- [x] **Verified live multitouch taps & swipes on `/dev/input/event2` (`"Essential PH-1 QTC800S Touchscreen"`)!**

### Phase 4: Firmware Packaging & Connectivity — `DONE` 🎉
- [x] Packaged all 99 mainline firmware blobs (including `hbtpcfg_qtc800s.dat`, `qtc800s_dsp.bin`, `libFastRPC_UTF_Forward_skel.so`) into `pmaports/device/testing/firmware-essential-mata/` (`Total missing: 0`)
- [x] **Bluetooth (`WCN3990` / `hci0`) LIVE & `UP RUNNING`!** (`qca/crbtfw21.tlv` + `qca/crnv21.bin`, WCN3990 PM8998 parent supplies `s3`/`s7` added in patch `0007`)
- [x] **Wi-Fi (`WCN3990` / `ath10k_snoc` `wlan0`), Modem (`4080000.remoteproc`), SIM Slot (`SIM/0`), & Dual-Stack 4G LTE Cellular Data (`rmnet_ipa0` / `qmapmux0.1`) LIVE!** Root-caused the ~150 ms post-EFS TrustZone XPU crash via `/sys/kernel/debug/mata_tz_log` + downstream `pil-msa.c:554` (`CONFIG_ESSENTIAL_NV`): Essential's ABL populates an 8 MB factory RF/NV carveout at `essential_nv` (`0xa0000000`, `size 0x800000`) that must be assigned to `VMID_HLOS` + `QCOM_SCM_VMID_MSS_MSA` (RW). Assigning `essential_nv` via `qcom,rmtfs-mem` (`qcom,client-id = <2>`, `qcom,vmid = <QCOM_SCM_VMID_MSS_MSA>`, patch `0011`) brought `wlan0` (2.4 GHz & 5 GHz 802.11ac) and `Modem/0` live. Added [mata-qmi-uim-fix.c](tools/mata/mata-qmi-uim-fix.c) (`libmata-qmi-uim-fix.so`, normalizing Essential's OEM `card_state = 0x4e` → `QMI_UIM_CARD_STATE_PRESENT`) so `SIM/0` (Verizon `311480`) works on cold boot. Fixed 3 mainline IPA v3.1 / GSI v1.x bugs: filter-table zero-rule init + `IPA_CMD_HDR_INIT_SYSTEM` (patch `0012`), GSI v1.x `CH_C_QOS.WRR_WEIGHT = 1` (mainline `0` starved the RE round-robin arbiter after the first TRE), and IPA `< v4.0` `pm_runtime_forbid` (eliminating `ENDP_INIT_CTRL` `SUSPEND_EN` vs `ipa_isr_thread` `pm_runtime_get_sync` deadlock, patch `0013`). **Verified cold-boot automatic Verizon 4G LTE dual-stack IPv4 & IPv6 (`0%` loss, `58 ms` RTT), pure LTE TLS 1.3 HTTPS (`https://one.one.one.one/cdn-cgi/trace`), and live SMS!**

### Phase 5: Power, Audio & Peripherals — `IN PROGRESS`
- [x] **Battery fuel gauge (`pmi8998_fg` / `bms`) LIVE!** Reports accurate `%`, `Charging`, voltage, temp, and `Good` health via ported `qcom_fg.c` (patch `0005`).
- [x] **CPU Frequency Scaling (`SAW4` AVS + `CPR3` + `qcom-cpufreq-hw-8998` OSM) LIVE & HARDWARE-VERIFIED!** Ported `cpr3.c` + `qcom-cpufreq-hw.c` (patch `0006`) and fixed real hardware scaling in patch `0016` (`qcom,msm8998-{gold,silver}-saw2-v4.1-l2` L2 SAW4 AVS nodes + `spm.c` zero-seq guard, `200 MHz` `osm_clk_src` RCG + `hmss_gpll0_clk_src` & `gcc_hmss_ahb_clk` critical clock, `SEQ_REG1 = apm_vc`, `per_core_dcvs` guard, plus `ufs-qcom` Hibern8/runtime-PM disable eliminating 5.6s UFS `host_reset` freezes): verified `1.90 GHz` silver / `2.36 GHz` gold (`7.98×` faster CPU, `8.47 GB/s` RAM `memcpy`) and `schedutil` idle scaling. Disabled deep PSCI `cpuidle` states (WFI-only, patch `0007`) eliminating `rcu_preempt` stalls.
- [x] **Native `1312×2560 @ 60 Hz` Display Edges + Teardrop Notch LIVE!** DPU `+64 px` plane offset (patch `0005`) + `gmobile` `essential,mata.json` cutout.
- [x] **Speaker Audio (`ADSP APR` + `QUATERNARY_MI2S_RX` + `TFA9891` + PipeWire) LIVE!** Wired `apr`/`q6afe`/`q6asm`/`q6adm`/`q6routing` + `qcom,sdm845-sndcard` (`Essential-PH1`, patch `0008`) + ALSA UCM2 profile packaged in `device-essential-mata` (`pkgver=7`). Verified live chime via `aplay` and `pw-play` (`Built-in Audio Speaker playback`).
- [x] **Volume Keys (`gpio-keys` / `input1`) LIVE** (`pm8998_gpio` 6 & 10).
- [x] **Top-Bezel RGB Notification LED (`pmi8998_lpg` / `rgb:status`) LIVE!** Wired channels `3` (Blue), `4` (Green), `5` (Red) in `msm8998-essential-mata.dts` (patch `0010`).
- [x] **Touchscreen Sleep/Wake Recovery** built natively into [mata-touchd](tools/mata/mata-touchd.c) (in-process DRM `dpms` monitor calling `FastRPC_Touch_UTF_Stop` on `Off` and `FastRPC_Touch_UTF_Start` on `On` over a single persistent FastRPC session—eliminating FastRPC session leaks from `SIGKILL` restarts).
- [x] **Clean `fsck`-free Boot & Permanent `slot_a` GPT `successful_boot` Flag** (`0x0077`, prevents 7-boot fallback to `slot_b`).
- [x] **Haptics (`pmi8998_haptics` / `spmi_haptics` on `/dev/input/event0`) LIVE!** Ported `qcom-pmi8998-haptics` (patch `0015`, `4255 µs` LRA) and verified live `FF_RUMBLE` buzz on hardware.
- [x] **System Suspend (`s2idle`) + Full PSCI OSI `C2D`/`C3`/`D4` L2 Cluster Power Collapse VERIFIED & ENABLED AT BOOT!** Enabled `CONFIG_SUSPEND=y`, `CONFIG_PM_WAKELOCKS=y`, `CONFIG_FW_CACHE=y`, and `CONFIG_QCOM_MPM=y`; fixed UFS resume `LINERESET` (`pa_err 0x80000010`) with `spm_lvl = UFS_PM_LVL_5` and cleared `ufshcd` `0 µs` `cpu_latency_qos` clamp (`ufshcd_pm_qos_exit`); wired MSM8998 MPM (`apss_mpm@7781b8`) + PSCI OSI `CPU_PD0..7` → `CLUSTER_0/1_PD` (`0x41000043` `C3+D4`) and fixed `qcom-cpufreq-hw` multi-PM-domain `"cprh"` lookup (patches `0017`–`0018`). Verified simultaneous `1.90`/`2.36 GHz` OSM DVFS + ~97% Silver/Gold `D4` L2 cluster collapse residency (screen `On` & `Off`, zero `dpu error enc 32`) + clean `s2idle` suspend/RTC-wakeup (`fail: 0`), and unmasked systemd `suspend.target`.
- [x] **System-Wide `s2idle`-Only `E3` (`0x42000343`, `notify-rpm`) + MPM `TIMER0`/`TIMER1 = 0xffffffff` VERIFIED!** Added `SYSTEM_PD` (`qcom,s2idle-only` → `GENPD_FLAG_RPM_ALWAYS_ON`) in `cpuidle-psci-domain.c` + `msm8998.dtsi` and disabled stale MPM timer expiry in `irq-qcom-mpm.c` (patch `0022`). Verified both 10s `rtcwake -m freeze` and 66s unplugged `systemctl suspend` with instant `pm8941_pwrkey` wakeup (`power-domain-system` `usage=1, rej=0, fail=0`). Enabled persistent `qcom_stats` + `99-log-vlow.sh` (`journalctl -t mata-vlow`) sleep telemetry; remaining RPM `vlow`/`vmin` XO shutdown (`Client Votes: 0x83818381`) requires auditing `clk_ignore_unused`/`pd_ignore_unused` and `regulator-always-on` sleep-set votes.
- [ ] Voice call / VoLTE earpiece & microphone audio routing
- [x] **Charging (`pmi8998_charger` / `qcom_smbx` + `pmi8998_rradc` + `simple-battery`) LIVE!** Enabled `pmi8998_charger` built-in with Essential PH-1 `3040 mAh` / `4.4 V` FV / `2.5 A` FCC profile, APSD SDP/CDP/DCP + USB-C Rp `1.5 A`/`3.0 A` current detection, and shared `"usb-plugin"` wake IRQ (patch `0019`). Verified live `/sys/class/power_supply/pmi8998-charger/` (`usbin_v`, `usbin_i`, `USB_TYPE`) and UPower `line_power_pmi8998_charger` + `time to full`.
- [ ] Optional 9V/12V USB-C PD (`pmi8998_pdphy` @ `0x1700`) & OTG VBUS boost (`smb1381`)
- [x] **All 3 Cameras (`qcom,msm8998-camss` + CCI + dual rear 13MP `imx258` RGB/Mono + front 8MP `imx268`) LIVE!** Added `CAMSS_8998`, fixed `mmcc-msm8998` `mclk0..3` `.mnd_width = 8`, added `reset-gpios` to `imx258`, wrote custom mainline `drivers/media/i2c/imx268.c`, and enabled `CONFIG_UDMABUF=y` (patches `0020`–`0021`). Verified all 3 sensors live in `libcamera` + Adreno 540 `FD540` GPU SoftISP + PipeWire (`30 fps` 13MP rear, `30.68 fps` 8MP / `90.83 fps` 720p front).
- [ ] VCM autofocus (`ak7371`), camera LED flash (`pmi8998_flash`)
- [ ] SLPI Sensors (auto-rotate), Fingerprint (`FPC1020`), NFC (`i2c_6`), ToF/Laser AF (`VL53L0X` @ `i2c_2`)

### Phase 6: postmarketOS / Nura (`pmaports`) Integration — `LIVE ON HARDWARE` 🎉
- [x] Synced `pmaports/` to latest `https://gitlab.nura.eco/nura/pmaports.git` (`bdab04d`), upgraded `pmbootstrap` to `3.13.1`, and committed branch `essential-mata-6.12` (`043f4d8`) with all 4 packages (`linux-postmarketos-qcom-msm8998` `6.12.123-r2` + 4-patch series + `CONFIG_RD_ZSTD=y` + `CONFIG_USB_CONFIGFS_NCM=y`, `device-essential-mata` + `mata-touchd` OpenRC & systemd services, `soc-qcom-msm8998`, and `firmware-essential-mata` with all 99 firmware blobs)
- [x] Built all 4 packages, generated Nura Phosh (`systemd-edge`) image, and flashed to `slot_a` (`boot_a` + `system_a`, keeping `slot_b` LineageOS untouched) — **logged into Phosh live on hardware with working touch, GPU, display, Bluetooth, USB NCM/SSH, and teardrop notch cutout!**
- [x] Synced all 17 mainline `6.12.123` patches (`0001`–`0017`), `CONFIG_SUSPEND=y`/`CONFIG_QCOM_MPM=y` kernel config, `mata-touchd` DPMS+suspend resync, `libmata-qmi-uim-fix.so`, ALSA UCM2, and `mata-tweaks.service` into `pmaports` (`linux-postmarketos-qcom-msm8998` `pkgrel=18`, `device-essential-mata` `pkgver=11`)
- [x] **Android App Compatibility on Nura (Waydroid):** Installed and initialized **`waydroid 1.6.3`** (`sudo waydroid init`, LineageOS 20.0 arm64 VANILLA + MAINLINE vendor, on-demand `waydroid-container.service`, `CONFIG_ANDROID_BINDER_IPC=y` + `CONFIG_PM_WAKELOCKS=y` + Adreno 540 Mesa GLES). Also tracking **Android Translation Layer (ATL)** as a lighter native GTK4/OpenGL alternative for standalone APKs.

---

## Current Known Issues & Technical Notes

1. **PSCI OS-Initiated (`OSI`) Idle (`C2D`/`C3`/`D4` Working; `E3` Deferred to `s2idle`):** Essential's TrustZone PSCI v1.0 firmware only supports OSI mode (`SET_SUSPEND_MODE(PC) = -3`). With `qcom-cpufreq-hw` resolving `"cprh"` by name so `200 MHz` OSM DVFS initializes alongside `"psci"` PM domains (patch `0018`), per-core `C2D`/`C3` (`0x40000003`) and Silver/Gold L2 cluster collapse `D4` (`0x41000043`) run cleanly at ~97% idle residency with zero DPU errors. System-level `E3` (`0x42000343` `notify-rpm`) remains excluded from runtime `cpuidle` until vMPM `TIMER0`/`TIMER1` (`0x7781b8+0x00`) sclk wakeup programming is added for `s2idle`.
2. **ABL Fastboot Quirks:** Essential PH-1's ABL does not implement `fastboot boot` (`unknown command`); always flash `boot_a` (`fastboot flash boot_a <img.img>` or `dd` to `/dev/disk/by-partlabel/boot_a` on device) and never touch `slot_b` (LineageOS 22.2).

---

## Progress Log

- **2026-12-22:**
  - Completed Phase 0: cloned `device_essential_mata`, `android_kernel_essential_msm8998` (`lineage-22.2`), and `pmaports` (Nura, `d233b3c`). Downloaded, verified, and extracted all firmware blobs (`vendor`, `modem`, `dsp`, `bluetooth`). Created [MATA_HARDWARE_MAP.md](MATA_HARDWARE_MAP.md) and `MASTER_PLAN.md`.
  - Phase 4: Packaged 96 lowercased mainline firmware blobs into `firmware-essential-mata` (`APKBUILD` + `firmware.files`).
  - Phase 2 & 3: Verified mainline `linux-msm8998` includes `panel-truly-nt35597.c` (confirmed live PH-1 uses `nt35597_dsc_wqxga_cmd_mata`). Identified touch AFE behind `qcom,hbtp-input` as Qualcomm QTC800S / ROHM (`hbtpcfg_qtc800s.dat`).
  - Phase 1: Cloned `msm8998-mainline/linux` (`6.1.0-rc3`), drafted `msm8998-essential-mata.dts`, cross-compiled `Image.gz-dtb` with `pmaports` `config-postmarketos-qcom-msm8998.aarch64`, and packed `boot.img` with stock offsets (`0x8000` / `0x01000000` / `0x00000100`).
    - Confirmed ABL requires compressed `Image.gz-dtb` + `essential,hw-id = <0 7 0>` + `qcom,board-id = <8 0>` + `qcom,msm-id = <292 0x20001>`.
    - Confirmed live `reserved-memory` matches `msm8998.dtsi` except `splash_region@9d400000`.
    - **Key bisect findings:**
      - Without `maxcpus=1`, mainline hangs solid on the Essential logo (secondary CPU bringup hang).
      - With `maxcpus=1`, mainline runs cleanly on CPU0 and hits a Linux software `panic()` (confirmed by `panic=5` → 5s loop, `panic=30` → 30s loop).
      - Ruled out `VFS: Unable to mount root fs` and `init` exit by embedding `initramfs` (`CONFIG_INITRAMFS_SOURCE`) with a non-exiting loop — still hits the 30s kernel `panic()` before `init`.
      - Next step: bisect which built-in kernel subsystem/driver is panicking on CPU0 (or capture early `dmesg` via UART / `pstore` without Fastboot clearing RAM).
      - **Linux 6.12 LTS upgrade:** Cloned upstream `linux-6.12.y` (`/tmp/ph1-linux-6.12`), built `boot-6.12.img` (15 MB) with `msm8998-essential-mata.dts`. **Confirmed 6.12 LTS fixes the secondary CPU bringup hang** (reaches `panic()` loop without `maxcpus=1`!).
  - **MAJOR BREAKTHROUGH (2026-12-22 evening):**
    - Proved `ramoops@a0800000` survives across `fastboot continue` (unlike `fastboot reboot`) once `no-map;` and `unbuffered;` are set — **full mainline `dmesg` visibility without a UART cable!**
    - `initcall_debug ignore_loglevel loglevel=8` pinpointed and fixed **3 consecutive mainline boot blockers**:
      1. `0.019s` TrustZone abort in `msm8998_pinctrl` (`&tlmm`) → fixed with `gpio-reserved-ranges = <0 4>, <81 4>;`
      2. `0.138s` `irq 58` storm in `qcom,wled` → fixed by disabling `pmi8998_wled` during bringup
      3. `0.179s` interconnect `sync_state()` reset in `of_platform_sync_state_init` → fixed with `initcall_blacklist=of_platform_sync_state_init`
    - Mainline Linux 6.1 now boots cleanly past `late_initcall_sync` into embedded `initramfs` (`/init`).
    - Audited `usb3` / `qusb2phy` in 6.1: added missing `vdd-supply = <&vreg_l1a_0p875>;` on `&qusb2phy` and discovered `CONFIG_NVMEM_QCOM_QFPROM` was disabled (causing `qusb2phy` to `-EPROBE_DEFER` forever). Enabling `CONFIG_NVMEM_QCOM_QFPROM=y` caused an instant (<2s) reboot (likely TZ fault on `qfprom@784000`).
    - **Key insight for next test:** Adding `/delete-property/ nvmem-cells;` to `&qusb2phy` (with `CONFIG_NVMEM_QCOM_QFPROM=n`) makes `phy-qcom-qusb2.c` skip `qfprom` cleanly (`qphy->cell = NULL`) so `qusb2phy` and `a800000.dwc3` can probe without touching `qfprom`!
  - **PHASE 1 COMPLETE — FIRST LIVE MAINLINE LINUX BOOT & USB SHELL ON PH-1 (2026-12-22 22:05 EST):**
    - Fixed `&usb3` + `&usb3phy` (removed OnePlus 5's USB 2.0-only `qcom,select-utmi-as-pipe-clk`, enabled `&usb3phy` with `vdda-phy-supply = <&vreg_l1a_0p875>` and `vdda-pll-supply = <&vreg_l2a_1p2>` matching `msm8998-fxtec-pro1.dts`).
    - Added PM8998 `PS_HOLD` warm-reset programming in `qcom-pon.c` and direct `qcom,pshold` (`restart@10ac000`, priority `255`) in `msm-poweroff.c` + DTS.
    - Added persistent `nc -l -p 2323 -e /bin/sh` shell listener to `initramfs_build/init`.
- **2026-12-23:**
  - **SPI5 (`blsp1_spi5`) + Touch AFE (`QTC800S`):** Wired `vreg_l6a_1p8` (`1.808V`), `vreg_l28a_3p0` (`3.008V`), `blsp1_spi5_default` (GPIOs `85–88`), and `ts_active` (GPIO `89`). Verified live hardware SPI transfer on `/dev/spidev1.0` (`32B` in `0.323 ms`, `96.7 KB/s`, zero errors). Saved `boot_phase6_spi5_pinmux_working.img` (commit `b1e398d64`).
  - **Audio (`TFA9891` + `msm8998` ASoC):** Added `nxp,tfa9891` (`0x92`) support to `sound/soc/codecs/tfa989x.c`, enabled `CONFIG_SND_SOC_TFA989X=m`, wired `speaker_amp: audio-codec@34` under `&blsp2_i2c3`. Verified `2-0034` binds cleanly to `tfa989x`. Installed & loaded `snd-soc-msm8998.ko`, `snd-soc-lpass-msm8998.ko`, and `snd-soc-qcom-common.ko` with zero errors. Saved `boot_phase7_tfa9891_working.img` (tag `phase7-tfa9891-working`, pushed `29639a7eb` to `mata-github/main`).
  - **Wi-Fi / Modem (`remoteproc0` / QRTR):** Compiled `tqftpserv` natively in Alpine (`/usr/bin/tqftpserv`). Verified all 3 Qualcomm daemons live on QRTR (`rmtfs` Service `14`, `tqftpserv` Service `4096`, `pd-mapper` Service `64`). Confirmed 100% match between LineageOS live `/proc/device-tree/reserved-memory/` and mainline `msm8998.dtsi`, and verified `memory@88f00000/qcom,vmid = <15>` with zero `qcom_scm` errors.
  - **Linux `6.12.123` LTS:** Ported `SYS_OFF_MODE_RESTART` priority `255` warm-reset patch to `drivers/power/reset/msm-poweroff.c`. Confirmed `CONFIG_PSTORE_RAM=y` & `CONFIG_PSTORE_CONSOLE=y` enabled; `ecm.usb0` still needs 1.8V UART debug.
  - **MAJOR BREAKTHROUGH — LINUX `6.12.123` LTS LIVE ON PH-1:**
    - Enabled `CONFIG_HWSPINLOCK_QCOM=y`, `CONFIG_INTERCONNECT_QCOM_MSM8998=y`, `CONFIG_QCOM_WDT=y`, `CONFIG_QCOM_CLK_SMD_RPM=y`, `CONFIG_REGULATOR_QCOM_SMD_RPM=y`, `CONFIG_QCOM_RPMCC=y`, and `CONFIG_SCSI_UFS_QCOM=y` (smoking gun: `QCOM_CLK_SMD_RPM` & `REGULATOR_QCOM_SMD_RPM` were `=m`).
    - Captured full `81.8K` boot log to `/mnt/root/612_boot.log` on UFS without UART; fixed `dwc3 a800000.usb: failed to enable ep0out` by restoring dual-PHY on `&usb3_dwc3` (with `/delete-property/ usb-role-switch;`).
    - Removed temporary `mata_deadman`, saved **`boot_6.12_working.img`** (`6.6M`, SHA-256 `65e92cde211df96f5ead4b17c933262af090db9bc790a51993441e6b6974f49b`). Verified live **`Linux (none) 6.12.123-dirty #19 SMP PREEMPT`** with **USB Ethernet (`172.16.42.1:2324`)** and **built-in UFS (`/dev/sda`–`/dev/sdf`)**!
    - **8-Core SMP LIVE on `6.12.123`:** Removed `maxcpus=1` → verified **`nproc == 8`** (all 8 Kryo 280 cores online). Saved **`boot_6.12_smp_working.img`**.
    - **DRM / DPU / `msmdrmfb` LIVE on `6.12.123`:** Enabled `CONFIG_DRM=y`, `CONFIG_DRM_MSM=m`, `CONFIG_DRM_PANEL_TRULY_NT35597_WQXGA=m`, wired `&mdss`/`&mdss_mdp`/`&mdss_dsi0`/`&mdss_dsi0_phy`/`panel@0` (`vdispp=&lab`, `vdispn=&ibb`), patched single-DSI NULL guards in `panel-truly-nt35597.c` (`dsi1_device` + `prepare()`). Verified **`msm 1.12.0`**, **`dpu hardware revision: 0x30000000`**, **`/dev/dri/card0`**, **`/dev/dri/renderD128`**, **`card0-DSI-1`**, and **`/dev/fb0: msmdrmfb frame buffer device`** with zero oopses! Saved **`boot_6.12_smp_drm_card0_working.img`**.
    - **Full DPU/DSC Pipeline & Backlight LIVE on `6.12.123`:** Enabled `pmi8998_wled` (`/sys/class/backlight/backlight`, `0–4095`), `vdd-supply = <&vreg_l1a_0p875>` on `&mdss_dsi0`, and `mdp_vsync_a` (`gpio10`) pinmux. Updated `panel-truly-nt35597.c` with PH-1 `1440×2560` timings, `mata_panel_on_cmds` (31 DCS commands, `120ms` after `0x11`, `50ms` after `0x29`, `post-panel-on` `0x29`), command mode, `dsi->dsc` (`1.1`, `720×32` 2-encoder DSC merge, `2 slices`, `8 bpc`, `8<<4 bpp`), `drm_dsc_pps_payload_pack()`, `mipi_dsi_picture_parameter_set()`, and `mipi_dsi_compression_mode(true)`. Verified via `/sys/kernel/debug/dri/0/state`: **`pingpong=32 32`, `mixer=32 32`, `ctl=# 32`, `dsc=32 32`**, `plane-0` (`fb=83`, `XR24`, `1440×2560`, `fbcon`) active on `crtc-0` → `DSI-1`. **Backlight physically lit (`4000/4095`)**, **all DSI0 PLL/byte/pixel/vsync/MDP clocks locked**, **`pp_tx_done_irq` (`420+`) & `te_rd_ptr_irq` (`1,783+` @ 60 Hz) firing with `underrun = 0`**. Also ported `vreg_l6a_1p8`, `vreg_l28a_3p0`, and `speaker_amp: audio-codec@34` (`nxp,tfa9891` + `vddd-supply`) cleanly (`boot_6.12_bisect1_working.img`). Remaining: `ctl_start_irq` (`IRQ [1, 10]`) at `0` / verify pixels under lit backlight.
    - **Display Panel & Reset Fixes (`6.12.123`):**
      - Fixed `panel-truly-nt35597.c`: added `if (!ctx->dsi[i]) continue;` in `truly_dcs_write()`/`truly_dcs_write_buf()`, added `ctx->panel.prepare_prev_first = true;` (eliminated `failed to tx cmd [0], err: -22` — all 31 init cmds, `0x11`, `0x29`, PPS, and `mipi_dsi_compression_mode(true)` send cleanly), and corrected mode clock `400000` (87 Hz) → `274333` (exact 60 Hz).
      - Fixed `msm8998-essential-mata.dts`: `reset-gpios = <&tlmm 94 GPIO_ACTIVE_LOW>;` (was `GPIO_ACTIVE_HIGH`, holding panel permanently in reset!). Flashed `/tmp/boot_6.12_reset_fix.img` and confirmed Essential logo flash on reset.
      - Fixed `dpu_hw_ctl.c`: removed unsafe `readl_relaxed(mdp + ...)` debug reads and removed non-existent `BIT(22)` DSC flush (`CTL_FLUSH` dropped from `0x40400000` → `0x40000000`).
      - **Bisect result:** Even with DSC completely disabled (`dsi->dsc = NULL`), `CTL_FLUSH = 0x40000000` (`INTF_1` only) and `enc32 intf1 ctl start interrupt wait failed` persist — proving the remaining blocker is base **DPU 3.0 (`msm8998`) `CTL_1` / `INTF_1` command-mode kickoff**, not DSC. Restored DSC (`if (i == 0)`).
    - **🎉 MAJOR MILESTONE — LIVE `1440×2560 @ 60Hz` DSC DISPLAY & `fbcon` CONSOLE ON MAINLINE LINUX `6.12.123`!!**
      - Root-caused and fixed **4 final display blockers**:
        1. **`dpu_3_0_msm8998.h`:** Removed non-existent SDM845 `.intr_start` (`INTR2` bits `9–13`) from `msm8998_ctl[]` (MSM8998 DPU 3.0 has no `CTL_START` IRQ in hardware; `dpu_encoder_phys_cmd_wait_for_commit_done()` now falls through cleanly to `PINGPONG_0` `pp_tx_done_irq`), and restored `msm8998_pp[].len = 0xd4` (preventing `disp_snapshot` SError).
        2. **`dpu_hw_top.c` + `dpu_hw_ctl.c`:** Set `MDP_DISP_INTF_SEL` (`0x004`) to `0x00000100` (`INTF_DSI << 8`, was `0x00000000`) and skipped `BIT(30)` (`INTF_1` flush) in Command Mode → `CTL_FLUSH = 0x00000000` with **zero DPU errors**.
        3. **`dsi_host.c`:** Fixed `slice_per_pkt = 2` (`wc = 1441` = `0x5a1`, `pkt_per_line = 1` → `COMP = 0x39003901`) matching PH-1 `config2`, AND fixed an **upstream Linux `6.12` `msm8998` clock bug** where `mdss_byte0_intf_clk` (a `clk_branch` with `CLK_SET_RATE_PARENT` directly on `byte0_clk_src`) halved `dsi0_pll_bit_clk` (`653.4 MHz` → `326.7 MHz`) and `mdss_byte0_clk` (`81.68 MHz` → `40.84 MHz`). With the fix, `dsi0_pll_bit_clk = 653,436,328 Hz`, `mdss_pclk0_clk = 108,906,055 Hz`, `mdss_byte0_clk = 81,679,541 Hz`.
        4. **`panel-truly-nt35597.c`:** Removed duplicate `0x11` after page `0x24`, added explicit `0x2A` (`0..1439`) + `0x2B` (`0..2559`), verified live panel BTA readbacks **`0A=0x9c` (Booster ON + Sleep Out + Display ON), `0C=0x77` (RGB888), `0E=0x80` (TE ON), `0F=0xc0` (Self-diagnostic PASS)**.
      - Confirmed **live `fbcon` console text** (`ESSENTIAL PH-1 MAINLINE LINUX 6.12.123!!` + `uname -a`) rendered crisply on the physical PH-1 screen with **zero DPU/DSI errors**!
      - **Zero-reboot `6.12.123` persistence & peripheral verification:**
        - Stripped all temporary `MATA_*` debug prints, committed clean fixes in `/tmp/ph1-linux-6.12` (`5f7ff5c95`, tag `display-6.12-working`), exported `0001-mata-bring-up-1440x2560-60Hz-DSC-display-WLED-TFA989.patch` + `boot_6.12_display_working.img`, and synced `msm8998-essential-mata.dts` into `linux-6.12/`.
        - Verified live on `6.12.123` (zero reboot): **I2C (`i2c-0..2`)**, **Bluetooth (`hci0` / `WCN3990`, `QCA setup on UART is completed`)**, **`ath10k_snoc` bound to `18800000.wifi`**, and **Modem (`4080000.remoteproc` `running` with `mba.mbn` + `modem.mdt`)**.
        - Built ready-to-flash **`boot_6.12_display_builtin.img`** (`DRM_MSM=y`, `DRM_PANEL_TRULY_NT35597_WQXGA=y`, `SPI=y`, `SPI_QUP=m`, `SPI_SPIDEV=m`, `SND_SOC_TFA989X=m`; config saved as `config-6.12-display-builtin`) and permanently installed both `/lib/modules/6.12.123-dirty/` and `/lib/modules/6.12.123+/` onto `/dev/sda8`.
    - Flashed to `boot_a` (`boot_phase1_working.img`): phone booted cleanly into `/init`, enumerated USB ECM gadget (`18d1:d001`, `172.16.42.1/24`), responded to ping in `0.078 ms`, and gave a live root shell (`Linux (none) 6.1.0-rc3 #22 SMP PREEMPT aarch64`). Saved full 1,177-line live `dmesg` to `mainline_live_boot.log`.
    - **Reproducible build & flash command:**
      ```bash
      # Bind-mount avoids space in workspace path for Linux Makefile
      sudo mount --bind "/path/to/linux-msm8998" /mnt/ph1-linux
      make -C /mnt/ph1-linux ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- -j$(nproc) Image.gz qcom/msm8998-essential-mata.dtb
      cat /mnt/ph1-linux/arch/arm64/boot/Image.gz /mnt/ph1-linux/arch/arm64/boot/dts/qcom/msm8998-essential-mata.dtb > /tmp/ph1-Image.gz-dtb
      mkbootimg --kernel /tmp/ph1-Image.gz-dtb \
        --cmdline "maxcpus=1 cpuidle.off=1 initcall_debug ignore_loglevel printk.devkmsg=on initcall_blacklist=of_platform_sync_state_init" \
        --base 0x00000000 --pagesize 4096 --kernel_offset 0x00008000 --ramdisk_offset 0x01000000 \
        --second_offset 0x00f00000 --tags_offset 0x00000100 -o /tmp/ph1-boot.img
      fastboot flash boot_a /tmp/ph1-boot.img && fastboot --set-active=a && fastboot continue
      ```
