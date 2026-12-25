# Essential Phone PH-1 (`essential-mata`) — Hardware & Mainline Porting Map

Mapped from:
- Downstream kernel source: `android_kernel_essential_msm8998` (`lineage-22.2`)
- Android device tree: `device_essential_mata`
- Archived postmarketOS port: `device-essential-mata`
- Extracted firmware blobs: `vendor/firmware` and `firmware`

---

## 1. Existing postmarketOS Port Status

- **Location:** `pmaports/device/archived/device-essential-mata` and `pmaports/device/archived/linux-essential-mata`
- **Why it was archived:** `# Archived: kernel does not compile` (in `APKBUILD`). It targeted the downstream Android 4.4.x kernel (`linux-essential-mata`) and relied on `mdss-fb-init-hack`.
- **Mainline status:** No upstream `.dts` exists in mainline Linux for `essential-mata`, though the SoC (`msm8998` / Snapdragon 835) has mature mainline support (see sibling devices like OnePlus 5/5T `cheeseburger`/`dumpling` and F(x)tec Pro1).

---

## 2. Bootloader, Storage & Partition Layout

| Property | Value | Source |
| :--- | :--- | :--- |
| SoC | Qualcomm Snapdragon 835 (`msm8998` v2.1) | `mata-dvt.dts` |
| Architecture | `aarch64` (Cortex-A73 / Kryo 280) | `BoardConfig.mk` |
| Storage | UFS (`1da4000.ufshc`), 4096-byte sectors | `fstab.mata`, `deviceinfo` |
| Partitioning | A/B slots (`boot`, `system`, `vendor`, `modem`, `dsp`), `recovery_as_boot` | `BoardConfig.mk` |
| Boot image | `pagesize=4096`, `base=0x00000000`, `kernel_offset=0x80000` (BoardConfig) / `0x8000` (pmOS), `ramdisk_offset=0x02700000`, `tags_offset=0x02500000`, appended DTB | `BoardConfig.mk`, `deviceinfo` |
| USB Controller | `a800000.dwc3` (Type-C) | `BoardConfig.mk` |

---

## 3. Hardware Subsystem Map & Mainline Readiness

| Subsystem | Hardware / Downstream Binding | Bus / PMIC | Mainline Linux Outlook |
| :--- | :--- | :--- | :--- |
| **PMICs** | `pm8998` + `pmi8998` | SPMI | **Supported** in mainline (`qcom-spmi-pmic`). |
| **Display Panel** | Novatek `NT35597` (`dsi_nt35597_dsc_cmd_mata`) or `OTM2503B` (`dsi_otm2503b_dsc_cmd`), 1312×2560 (active) / 1440×2560 (panel), **DSI command mode + DSC** | `mdss_dsi0`, GPIOs 94 & 10 | **Needs panel driver + DSC config.** Init sequence is in `dsi-panel-nt35597-dsc-wqxga-cmd-mata.dtsi`. |
| **Backlight** | `pmi8998_wled` (`bl_ctrl_wled`) | PMI8998 | **Supported** (`qcom-wled`). |
| **Touchscreen** | `qcom,hbtp-input` (Qualcomm Host-Based Touch Processing) | SPI / userspace daemon | **Major hurdle.** HBTP relies on a proprietary userspace daemon on Android; needs investigation for mainline touch driver support or direct SPI touch IC driver. |
| **GPU** | Adreno 540 | `msm8998` | **Supported** (`msm` / Freedreno). Firmware in `vendor/firmware/a540_gpmu.fw2`, `a530_*`. |
| **Wi-Fi** | Qualcomm `WCN3990` (`qca,wcn3990`) | SNOC / `mss` remoteproc | **Supported** (`ath10k_snoc`). Firmware in `firmware/modem` + `vendor/firmware/wlan`. |
| **Bluetooth** | Qualcomm `WCN3990` (Cherokee) | UART / SPMI supplies (`s3`, `s5`, `l7`, `l17`, `l25`, `pmi8998_bob_pin1`) | **Supported** (`hci_qca`). Firmware in `firmware/bluetooth` (`CRBTFW21.TLV`, `CRNV21.bin`). |
| **Audio Codec** | Qualcomm `WCD934x` (`tavil_codec`) | Slimbus | **Supported** in mainline (`wcd934x`), needs ALSA UCM profile (use `device_essential_mata/audio/` as reference). |
| **Speaker Amp** | NXP `TFA9891` (`nxp,tfa98xx` @ `0x34`) | `i2c_9` | **Partial/Community** (`tfa98xx` / `tfa989x`). Config blob: `vendor/firmware/TFA9891.cnt`. |
| **Charging & Battery** | `pmi8998_charger` + `pmi8998_fg` + `smb1381` parallel charger (`smb138x_vbus`), 3040 mAh | SPMI / I2C | **Supported** (`qcom_pmi8998_charger`, `qcom_fg`). |
| **USB-C PD** | `pmi8998_pdphy` (`vbus-supply = <&smb138x_vbus>`) | PMI8998 | **Supported** (`qcom-pmic-typec`). |
| **Haptics** | `pmi8998_haptics` | PMI8998 | **Supported** (`qcom-spmi-haptics`). |
| **Buttons** | `gpio-keys` (`pm8998_gpios` 6 & 10) | PM8998 | **Supported** (`gpio-keys`). |
| **NFC** | Qualcomm `qcom,nq-nci` (and Sony FeliCa `sony,cxd224x-i2c` on `-f` variant) | `i2c_6` (BLSP1 QUP6) | **Supported** (`nxp-nci` / `sn100`). |
| **Fingerprint** | `fpc,fpc1020` | SPI | Typically unused or userspace-only in mainline Linux. |
| **Laser AF / ToF** | STMicro `VL53L0X` (`st,stmvl53l0`) | `i2c_2` (BLSP1 QUP2), `pm8998_l21` | **Supported** (`vl53l0x-i2c`). |
| **Mod / 360 Camera Pins** | `essential,sidecar` / `essential,apr` (SiBEAM 60 GHz Wireless USB) | PCIe / proprietary | **Proprietary / out of scope** for initial bringup. |
| **Modem / DSP** | Qualcomm `mss`, `adsp`, `cdsp`, `slpi` | Remoteproc | **Supported** in mainline (`qcom_q6v5_*`). Firmware in `firmware/modem` and `firmware/dsp`. |

---

## 4. Recommended Next Steps for a Mainline postmarketOS Port

1. **Bootstrap a minimal mainline DTS (`msm8998-essential-mata.dts`):**
   - Include `msm8998.dtsi` and reference `msm8998-oneplus-cheeseburger.dts` or `msm8998-fxtec-pro1.dts`.
   - Delete CoreSight nodes (`etf`, `etm0`–`etm7`, `etr`, `funnel0/1`, `replicator1`, `stm`) to avoid retail-hardware boot panics.
   - Start with `clk_ignore_unused` in `bootargs`, simple-framebuffer (`simplefb`) or UART/USB gadget (`g_ether` / `configfs`) to get an SSH shell over USB first.
2. **Bring up Display + Backlight:**
   - Port the `NT35597` command-mode DSC init sequence from `dsi-panel-nt35597-dsc-wqxga-cmd-mata.dtsi` and wire `pmi8998_wled`.
3. **Investigate Touchscreen (`qcom,hbtp-input`):**
   - Check the downstream kernel drivers/config for the underlying SPI touch controller used behind HBTP (this is the biggest UX blocker on PH-1).
4. **Wire up Firmware & Peripherals:**
   - Package the extracted blobs from `vendor/firmware` and `firmware` into a `firmware-essential-mata` APKBUILD for Wi-Fi (`ath10k`), BT (`hci_qca`), Adreno 540, and remoteproc (`adsp`/`mss`).
