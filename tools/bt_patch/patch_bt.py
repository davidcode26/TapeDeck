#!/usr/bin/env python3
"""
Generates components/bt: ESP-IDF's Bluetooth component with the Tape Deck
patches: track info and cover art for speakers (AVRCP Target), and pairing only
when the user asks for it.

The framework package is never modified. components/bt is a tree of symlinks
into it; only the directories that hold patched files are real, and only the
patched files are copies. ESP-IDF picks a project component over the framework
one of the same name.

Run directly (python3 tools/bt_patch/patch_bt.py [IDF_PATH]) or from PlatformIO
as an extra script (platformio.ini: extra_scripts = pre:tools/bt_patch/patch_bt.py).
Re-generates only when the framework or this patch changes.
"""
import hashlib
import os
import shutil
import sys

HERE = os.path.dirname(os.path.abspath(__file__)) if "__file__" in globals() else None
BD = "host/bluedroid"
LP = "porting_btdm/controller/btdm_common/src/btdm_lp.c"

# (path inside components/bt, [(old, new), ...]); every old must occur exactly once
REPLACE = {
    BD + "/btc/profile/std/avrc/btc_avrc.c": [
        ("static UINT8 opcode_from_pdu(UINT8 pdu);\n",
         "static UINT8 opcode_from_pdu(UINT8 pdu);\n"
         "/* Tape Deck patch: Target media information (btc_avrc_tg_media.c) */\n"
         "BOOLEAN btc_avrc_tg_media_handle(tAVRC_COMMAND *cmd, UINT8 ctype, UINT8 label);\n"),
        ("    case AVRC_PDU_GET_PLAY_STATUS:\n"
         "    case AVRC_PDU_GET_ELEMENT_ATTR:\n"
         "    case AVRC_PDU_INFORM_DISPLAY_CHARSET:\n",
         "    case AVRC_PDU_GET_PLAY_STATUS:\n"
         "    case AVRC_PDU_GET_ELEMENT_ATTR:\n"
         "    case AVRC_PDU_INFORM_DISPLAY_CHARSET:\n"
         "        if (btc_avrc_tg_media_handle(pavrc_cmd, ctype, label)) {\n"
         "            break;     /* Tape Deck patch */\n"
         "        }\n"
         "        /* fall through */\n"),
        ("#endif /* #if BTC_AV_INCLUDED */",
         "/* Tape Deck patch: lets btc_avrc_tg_media.c answer through the normal path */\n"
         "void btc_avrc_tg_send_meta_rsp(UINT8 label, UINT8 ctype, tAVRC_RESPONSE *rsp)\n"
         "{\n"
         "    send_metamsg_rsp(btc_rc_cb.rc_handle, label, ctype, rsp);\n"
         "}\n\n"
         "#endif /* #if BTC_AV_INCLUDED */"),
    ],
    BD + "/stack/avrc/avrc_sdp.c": [
        ("UINT16 AVRC_AddRecord(UINT16 service_uuid, char *p_service_name, char *p_provider_name,\n",
         "/* Tape Deck patch: cover-art PSM from btc_avrc_tg_media.c, 0 = none */\n"
         "extern UINT16 avrc_tg_cover_art_psm(void);\n\n"
         "UINT16 AVRC_AddRecord(UINT16 service_uuid, char *p_service_name, char *p_provider_name,\n"),
        ("    /* add supported feature */\n",
         "    /* Tape Deck patch: a Target that serves cover art is AVRCP 1.6 (AVCTP 1.4) and lists\n"
         "     * the browsing channel and the BIP OBEX channel as additional protocols. */\n"
         "    if (service_uuid == UUID_SERVCLASS_AV_REM_CTRL_TARGET) {\n"
         "        UINT16 ca_psm = avrc_tg_cover_art_psm();\n"
         "        if (ca_psm) {\n"
         "            tSDP_PROTOCOL_ELEM proto[2] = {\n"
         "                {UUID_PROTOCOL_L2CAP, 1, {AVCT_PSM, 0}},\n"
         "                {UUID_PROTOCOL_AVCTP, 1, {AVCT_REV_1_4, 0}},\n"
         "            };\n"
         "            tSDP_PROTO_LIST_ELEM add[2];\n"
         "            memset(add, 0, sizeof(add));\n"
         "            add[0].num_elems = 2;\n"
         "            add[0].list_elem[0].protocol_uuid = UUID_PROTOCOL_L2CAP;\n"
         "            add[0].list_elem[0].num_params = 1;\n"
         "            add[0].list_elem[0].params[0] = AVCT_BR_PSM;\n"
         "            add[0].list_elem[1].protocol_uuid = UUID_PROTOCOL_AVCTP;\n"
         "            add[0].list_elem[1].num_params = 1;\n"
         "            add[0].list_elem[1].params[0] = AVCT_REV_1_4;\n"
         "            add[1].num_elems = 2;\n"
         "            add[1].list_elem[0].protocol_uuid = UUID_PROTOCOL_L2CAP;\n"
         "            add[1].list_elem[0].num_params = 1;\n"
         "            add[1].list_elem[0].params[0] = ca_psm;\n"
         "            add[1].list_elem[1].protocol_uuid = UUID_PROTOCOL_OBEX;\n"
         "            add[1].list_elem[1].num_params = 0;\n"
         "            result &= SDP_AddProtocolList(sdp_handle, 2, proto);\n"
         "            result &= SDP_AddAdditionProtoLists(sdp_handle, 2, add);\n"
         "            result &= SDP_AddProfileDescriptorList(sdp_handle, UUID_SERVCLASS_AV_REMOTE_CONTROL, AVRC_REV_1_6);\n"
         "            supported_feature |= AVRC_SUPF_TG_COVER_ART;\n"
         "        }\n"
         "    }\n\n"
         "    /* add supported feature */\n"),
    ],
    BD + "/stack/btm/btm_sec.c": [
        ("void BTM_SetPairableMode (BOOLEAN allow_pairing, BOOLEAN connect_only_paired)\n{\n",
         "extern int td_may_pair(const UINT8 *bda);     /* Tape Deck patch: btm_td_pairing.c */\n\n"
         "void BTM_SetPairableMode (BOOLEAN allow_pairing, BOOLEAN connect_only_paired)\n{\n"),
        ("    if (btm_cb.pairing_disabled) {\n", "    if (!td_may_pair(evt_data.bd_addr)) {      /* Tape Deck patch */\n"),
        ("    if (!p_cb->pairing_disabled && (p_cb->cfg.pin_type", "    if (td_may_pair(p_bda) && (p_cb->cfg.pin_type"),
        ("    else if (p_cb->pairing_disabled\n", "    else if (!td_may_pair(p_bda)\n"),
        # a device whose calls aren't taken (esp_td_refuse): told no before a link exists
        ("    tBTM_SEC_DEV_REC  *p_dev_rec = btm_find_dev (bda);\n"
         "    /* Some device may request a connection before we are done with the HCI_Reset sequence */\n",
         "    tBTM_SEC_DEV_REC  *p_dev_rec = btm_find_dev (bda);\n"
         "    extern int td_refused(const UINT8 *bda);      /* Tape Deck patch: btm_td_pairing.c */\n"
         "    if (td_refused(bda)) {\n"
         "        BTM_TRACE_WARNING (\"Tape Deck: a call from the speaker isn't taken now\\n\");\n"
         "        btsnd_hcic_reject_conn (bda, HCI_ERR_HOST_REJECT_DEVICE);\n"
         "        return;\n"
         "    }\n"
         "    /* Some device may request a connection before we are done with the HCI_Reset sequence */\n"),
    ],
    LP: [
        # a controller that is told at its start not to sleep (bt_core_doze) has no memory for its sleep: what would be written there stays out. It did, and the deck crashed
        ("void\nbtdm_lp_enable_clock(esp_bt_ctrl_btdm_config_t *cfg)\n{\n",
         "static bool s_td_sleeps;                          /* Tape Deck patch: what the controller was told. This comes before btdm_lp_init() */\n"
         "void\nbtdm_lp_enable_clock(esp_bt_ctrl_btdm_config_t *cfg)\n{\n    s_td_sleeps = cfg->sleep_en;\n"),
        ("    ESP_LOGI(BTDM_LOG_TAG, \"Bluetooth modem sleep is enabled\");\n",
         "    ESP_LOGI(BTDM_LOG_TAG, \"Bluetooth modem sleep is %s\", s_td_sleeps ? \"enabled\" : \"off\");\n    if (s_td_sleeps) {\n"),
        ("#endif /* FREERTOS_USE_TICKLESS_IDLE */\n#endif // UC_BT_CTRL_SLEEP_ENABLE\n",
         "#endif /* FREERTOS_USE_TICKLESS_IDLE */\n    }\n#endif // UC_BT_CTRL_SLEEP_ENABLE\n"),
        ("    /* Create a new regdma link for BLE related register restoration */\n",
         "    if (s_td_sleeps) {\n    /* Create a new regdma link for BLE related register restoration */\n"),
        ("#endif /* UC_BT_CTRL_SLEEP_ENABLE && CONFIG_FREERTOS_USE_TICKLESS_IDLE */\n#endif /* CONFIG_PM_ENABLE */\n",
         "    }\n#endif /* UC_BT_CTRL_SLEEP_ENABLE && CONFIG_FREERTOS_USE_TICKLESS_IDLE */\n#endif /* CONFIG_PM_ENABLE */\n"),
        ("    esp_pm_unregister_skip_light_sleep_callback(r_btdm_sleep_should_skip_light_sleep_check);\n",
         "    if (s_td_sleeps) {\n    esp_pm_unregister_skip_light_sleep_callback(r_btdm_sleep_should_skip_light_sleep_check);\n"),
        ("    btdm_lp_modem_state_deinit();\n#endif", "    btdm_lp_modem_state_deinit();\n    }\n#endif"),
    ],
    BD + "/stack/btm/btm_acl.c": [
        # links that don't go to sleep, not for the other side either (esp_td_awake)
        ("    /* First, check if hold mode is supported */\n    if (*settings != HCI_DISABLE_ALL_LM_MODES) {\n        if ( (*settings & HCI_ENABLE_MASTER_SLAVE_SWITCH) && (!HCI_SWITCH_SUPPORTED(localFeatures)) ) {\n            *settings &= (~HCI_ENABLE_MASTER_SLAVE_SWITCH);\n            BTM_TRACE_API (\"BTM_SetLinkPolicy switch",
         "    extern int td_stays_awake(void);              /* Tape Deck patch: btm_td_pairing.c */\n    if (td_stays_awake()) *settings &= (~HCI_ENABLE_SNIFF_MODE);\n\n    /* First, check if hold mode is supported */\n    if (*settings != HCI_DISABLE_ALL_LM_MODES) {\n        if ( (*settings & HCI_ENABLE_MASTER_SLAVE_SWITCH) && (!HCI_SWITCH_SUPPORTED(localFeatures)) ) {\n            *settings &= (~HCI_ENABLE_MASTER_SLAVE_SWITCH);\n            BTM_TRACE_API (\"BTM_SetLinkPolicy switch"),
    ],
    BD + "/stack/btm/btm_pm.c": [
        # links that don't go to sleep (esp_td_awake)
        ("    /* take out the force bit */\n    mode = p_mode->mode & ~BTM_PM_MD_FORCE;\n",
         "    /* take out the force bit */\n    mode = p_mode->mode & ~BTM_PM_MD_FORCE;\n"
         "    extern int td_stays_awake(void);              /* Tape Deck patch: btm_td_pairing.c */\n"
         "    if (mode == BTM_PM_MD_SNIFF && td_stays_awake()) return BTM_SUCCESS;\n"),
    ],
    BD + "/CMakeLists.txt": [
        ('    "${CMAKE_CURRENT_LIST_DIR}/stack/btm/btm_sec.c"\n',
         '    "${CMAKE_CURRENT_LIST_DIR}/stack/btm/btm_sec.c"\n'
         '    "${CMAKE_CURRENT_LIST_DIR}/stack/btm/btm_td_pairing.c"\n'),
        ('    "${CMAKE_CURRENT_LIST_DIR}/btc/profile/std/avrc/btc_avrc.c"\n',
         '    "${CMAKE_CURRENT_LIST_DIR}/btc/profile/std/avrc/btc_avrc.c"\n'
         '    "${CMAKE_CURRENT_LIST_DIR}/btc/profile/std/avrc/btc_avrc_tg_media.c"\n'),
    ],
}

ADD = {
    BD + "/btc/profile/std/avrc/btc_avrc_tg_media.c": "files/btc_avrc_tg_media.c",
    BD + "/stack/btm/btm_td_pairing.c": "files/btm_td_pairing.c",
    BD + "/api/include/api/esp_td_pairing.h": "files/esp_td_pairing.h",
    BD + "/api/include/api/esp_avrc_tg_media.h": "files/esp_avrc_tg_media.h",
}


# Espressif's controller for the ESP32-S31, repaired by them, for ESP-IDF 6.1.1 (build a30c9a9; Apache 2.0, see NOTICE in esp32s31-bt-lib):
# https://github.com/espressif/esp-idf/issues/19575#issuecomment-8060212152. The one that comes with 6.1.1 (57b4495) stops sending its own
# messages to an iPhone or iPad that is on 2.4 GHz Wi-Fi, and hangs up after 30 s (0x22). 6.1.2 is to have the repair: another library than
# that one is left alone, and then this and files/libbredr_app.a can go.
LIB = "controller/lib_esp32s31/esp32s31-bt-lib/libbredr_app.a"
LIB_BROKEN = "c8c5c31694094c6658246d15c954d60443ac535989950769bd77e36f1075ae07"


def lib_is_broken(src):
    p = os.path.join(src, LIB)
    if not os.path.exists(p):
        return False
    with open(p, "rb") as f:
        return hashlib.sha256(f.read()).hexdigest() == LIB_BROKEN


def fingerprint(src, here):
    h = hashlib.sha256()
    for rel in sorted(REPLACE):
        with open(os.path.join(src, rel), "rb") as f:
            h.update(f.read())
    for name in sorted(os.listdir(here)) + ["files/" + n for n in sorted(os.listdir(os.path.join(here, "files")))]:
        p = os.path.join(here, name)
        if os.path.isfile(p):
            with open(p, "rb") as f:
                h.update(f.read())
    h.update(b"lib" if lib_is_broken(src) else b"")
    h.update(os.path.realpath(src).encode())
    return h.hexdigest()


def generate(idf_path, project_dir, here):
    src = os.path.join(idf_path, "components", "bt")
    dst = os.path.join(project_dir, "components", "bt")
    stamp = os.path.join(dst, ".tapedeck-patch")
    fp = fingerprint(src, here)
    if os.path.exists(stamp) and open(stamp).read().strip() == fp:
        return False

    if os.path.lexists(dst):
        shutil.rmtree(dst) if not os.path.islink(dst) else os.unlink(dst)
    add = dict(ADD)
    if lib_is_broken(src):
        add[LIB] = "files/libbredr_app.a"
    changed = set(REPLACE) | set(add)
    # directories that must be real because something below them changes
    real = {""}
    for rel in changed:
        d = os.path.dirname(rel)
        while d:
            real.add(d)
            d = os.path.dirname(d)

    def build(rel):
        sdir = os.path.join(src, rel)
        ddir = os.path.join(dst, rel)
        os.makedirs(ddir, exist_ok=True)
        for name in os.listdir(sdir):
            r = os.path.join(rel, name) if rel else name
            if r in changed:
                continue
            if os.path.isdir(os.path.join(sdir, name)) and r in real:
                build(r)
            else:
                os.symlink(os.path.join(sdir, name), os.path.join(ddir, name))

    build("")
    for rel, edits in REPLACE.items():
        with open(os.path.join(src, rel), encoding="utf-8") as f:
            text = f.read()
        for old, new in edits:
            n = text.count(old)
            if n != 1:
                raise SystemExit("bt patch: expected one match in %s, found %d:\n%s" % (rel, n, old[:200]))
            text = text.replace(old, new)
        with open(os.path.join(dst, rel), "w", encoding="utf-8") as f:
            f.write(text)
    for rel, file in add.items():
        shutil.copyfile(os.path.join(here, file), os.path.join(dst, rel))
    with open(stamp, "w") as f:
        f.write(fp + "\n")
    print("Tape Deck: generated patched components/bt (track info and cover art for speakers, pairing on request)")
    return True


if __name__ == "__main__" and "Import" not in globals():
    idf = sys.argv[1] if len(sys.argv) > 1 else os.environ.get("IDF_PATH") or os.path.expanduser(
        "~/.platformio/packages/framework-espidf")
    proj = os.path.abspath(os.path.join(HERE, "..", ".."))
    generate(idf, proj, HERE)
else:  # PlatformIO extra script
    Import("env")  # noqa: F821
    _proj = env.subst("$PROJECT_DIR")  # noqa: F821
    _here = os.path.join(_proj, "tools", "bt_patch")
    _idf = env.PioPlatform().get_package_dir("framework-espidf")  # noqa: F821
    generate(_idf, _proj, _here)
