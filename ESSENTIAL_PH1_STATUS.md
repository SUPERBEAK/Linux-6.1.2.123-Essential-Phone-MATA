# Essential Phone PH-1 (`essential-mata`) — Mainline Linux 6.12.123 Status

**Device:** Essential Phone PH-1 (`essential-mata`, Qualcomm Snapdragon 835 / `msm8998`)  
**Kernel:** Mainline Linux `6.12.123` LTS (`arch/arm64/boot/dts/qcom/msm8998-essential-mata.dts`)  
**Userspace:** Nura / postmarketOS `systemd-edge` (Phosh) on `slot_a`  
**Last Verified on Hardware:** 2026-12-24

---

## Confirmed Working Hardware & Subsystems

| Subsystem | Status | Implementation / Verification Notes |
| :--- | :--- | :--- |
| **Display (Panel + Backlight)** | **Working** | Native `1312×2560 @ 60 Hz` visible area (`1440×2560` DSC over DSI0, Novatek `NT35597`, DPU `+64 px` active-area offset, `pmi8998_wled` backlight, Phosh teardrop notch cutout) |
| **GPU (3D Acceleration)** | **Working** | Adreno 540 (`FD540`, OpenGL ES 3.1 on Mesa, `PM8005 S1` `VDD_GFX` supply, ZAP shader loaded) |
| **Touchscreen + Sleep/Wake** | **Working** | Qualcomm `QTC800S` via SLPI FastRPC (`VMID_SSC_Q6 = 38`) + userspace `/dev/uinput` daemon `mata-touchd` + `mata-touch-wake.service` |
| **UFS Internal Storage** | **Working** | All 6 UFS LUNs (`/dev/sda`–`/dev/sdf`), ext4 rootfs on `slot_a` (`system_a`), GPT `successful_boot` flag set |
| **USB-C Gadget (NCM / SSH)** | **Working** | `a800000.dwc3` peripheral mode, USB NCM Ethernet (`172.16.42.1`) + SSH |
| **CPU Frequency Scaling** | **Working** | MSM8998 `CPR3` + `qcom-cpufreq-hw-8998` OSM (`300 MHz` idle up to `1.90 GHz` silver / `2.36 GHz` gold, `schedutil` governor, WFI-only `cpuidle`) |
| **Battery Fuel Gauge** | **Working** | `pmi8998_fg` (`qcom_fg`, `/sys/class/power_supply/bms`) — accurate percentage, voltage, temperature, and charging status |
| **Speaker Audio** | **Working** | ADSP APR (`q6afe`/`q6asm`/`q6adm`/`q6routing`) → `QUATERNARY_MI2S_RX` → `TFA9891` amp + ALSA UCM2 + PipeWire |
| **Bluetooth** | **Working** | `WCN3990` (`hci0` `UP RUNNING`, `qca/crbtfw21.tlv` + `qca/crnv21.bin`) |
| **Wi-Fi (2.4 GHz & 5 GHz)** | **Working** | `WCN3990` (`ath10k_snoc` `wlan0`, 802.11ac 2.4/5 GHz, verified DHCP + HTTPS + clean disconnect/toggle & seamless handover to 4G LTE) |
| **MPSS Cellular Modem** | **Working** | `4080000.remoteproc` boots cleanly with zero crashes after assigning `essential_nv` (`0xa0000000`, 8 MB) to `QCOM_SCM_VMID_MSS_MSA` |
| **SIM Card Slot** | **Working** | Active physical Verizon SIM (`311-480`) detected on cold boot (`/org/freedesktop/ModemManager1/SIM/0`, IMSI/ICCID/own number) via `libmata-qmi-uim-fix.so` (`card_state = 0x4e` → `PRESENT`) |
| **4G LTE Cellular Data** | **Working** | Dual-stack IPv4 & IPv6 on `rmnet_ipa0` / `qmapmux0.1` (`apn=vzwinternet`) auto-connects on cold boot; verified `0%` packet loss (`58 ms` IPv4 / `64 ms` IPv6) and pure-LTE TLS 1.3 HTTPS (`https://one.one.one.one/cdn-cgi/trace`) |
| **SMS** | **Working** | Confirmed working over Verizon 4G LTE on live hardware |
| **Top-Bezel RGB Notification LED** | **Working** | `pmi8998_lpg` (`/sys/class/leds/rgb:status`, channels 3/4/5 = Blue/Green/Red) |
| **Physical Buttons** | **Working** | Power (`pm8998_pon`) + Volume Up/Down (`gpio-keys`) |

---

## Known Issues & Remaining Bringup Items

- **System Suspend (`s2idle`):** Idle system suspend is currently masked (`sleep.target`/`suspend.target`) pending WCN3990/MPSS suspend-resume fixes.
- **Not Yet Brought Up / Verified:**
  - Voice calls / VoLTE earpiece & microphone audio routing
  - USB-C PD & fast charging (`pmi8998_charger` / `smb1381` / `pmi8998_pdphy`)
  - Haptics (`pmi8998_haptics`)
  - SLPI sensors (accelerometer / gyroscope / auto-rotate)
  - Cameras, NFC, fingerprint sensor, ToF laser AF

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
