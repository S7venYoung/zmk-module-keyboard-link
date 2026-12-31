# zmk-module-keyboard-link

可复用的 **ZMK 4.1 伴侣模块**，为任意 ZMK 键盘提供：
- **独立 BLE 伴侣通道（Identity 1）**：单手机持久绑定、静默低频广播与前台自动回连同步，不占用键盘正常 HID 通道；
- **14 天每日按键统计 + 双手电量/续航追踪**：按键数通过 `CONFIG_ZMK_KB_LINK_KEY_COUNT` 自由配置（1–128）；
- **双屏 `nice!view` 160×68 自定义主题**：内置 7 套单色主题 + 第 8 套 Studio 自定义上传主题，分体键盘自动通过 `ZMK_SPLIT_RELAY_EVENT` 同步左右屏；
- **`&kb_link` 行为**：短按切换主题，长按 4 秒首次配对授权，连续长按两次 10 秒清除手机绑定。

---

## 快速接入（3 步）

### 1. 在 `config/west.yml` 引入模块
```yaml
manifest:
  remotes:
    - name: s7venyoung
      url-base: https://github.com/S7venYoung
  projects:
    - name: zmk-module-keyboard-link
      remote: s7venyoung
      revision: main
```

### 2. 在 `.conf` 中启用配置

**主控侧（Central / 单体键盘）**：
```kconfig
CONFIG_ZMK_KB_LINK=y
CONFIG_ZMK_KB_LINK_DEVICE_NAME="Sofle Link"
CONFIG_ZMK_KB_LINK_KEY_COUNT=64

# 如使用双 nice!view 屏幕：
CONFIG_ZMK_KB_LINK_DISPLAY_NICE_VIEW=y
CONFIG_ZMK_KB_LINK_LEFT_LABEL="SOFLE L"
CONFIG_ZMK_DISPLAY_STATUS_SCREEN_CUSTOM=y
CONFIG_NICE_VIEW_WIDGET_STATUS=n
CONFIG_LV_USE_IMAGE=y
CONFIG_ZMK_WPM=y

# 独立 BLE 身份所需参数：
CONFIG_HWINFO=y
CONFIG_BT_MAX_CONN=7
CONFIG_BT_MAX_PAIRED=7
CONFIG_BT_ID_MAX=2
CONFIG_BT_BONDABLE_PER_CONNECTION=y
CONFIG_BT_EXT_ADV=y
CONFIG_BT_EXT_ADV_MAX_ADV_SET=2
CONFIG_BT_CTLR_ADV_SET=2
CONFIG_BT_KEYS_OVERWRITE_OLDEST=n
```

**从机侧（Peripheral，如有 `nice!view` 屏幕）**：
```kconfig
CONFIG_ZMK_DISPLAY=y
CONFIG_ZMK_KB_LINK_DISPLAY_NICE_VIEW=y
CONFIG_ZMK_KB_LINK_RIGHT_LABEL="SOFLE R"
CONFIG_ZMK_DISPLAY_STATUS_SCREEN_CUSTOM=y
CONFIG_NICE_VIEW_WIDGET_STATUS=n
CONFIG_LV_USE_IMAGE=y
CONFIG_SETTINGS=y
```

### 3. 在 `.keymap` 绑定 `&kb_link` 并复用构建工作流
```dts
behaviors {
    kb_link: kb_link {
        compatible = "zmk,behavior-kb-link";
        #binding-cells = <0>;
        display-name = "Keyboard Link";
    };
};

combos {
    compatible = "zmk,combos";
    link_toggle {
        timeout-ms = <60>;
        key-positions = <39 62>; /* 替换为你的双 Shift 或任意两键 */
        bindings = <&kb_link>;
    };
};
```

在 `.github/workflows/build.yml` 中直接复用本仓库的构建流（自动打好 BLE 隔离补丁）：
```yaml
jobs:
  build:
    uses: S7venYoung/zmk-module-keyboard-link/.github/workflows/build-reusable.yml@main
    with:
      central-shield: "eyelash_sofle_left nice_view"
      peripheral-shield: "eyelash_sofle_right nice_view"
      artifact-name: "sofle-mobile-firmware"
```
