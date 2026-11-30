import io

dialog_en = '''
/* Port Forwarding Settings Dialog */
ID_DLG_PORTFWD DIALOGEX 6, 18, 300, 250
STYLE WS_POPUP | WS_VISIBLE | WS_CAPTION | WS_SYSMENU | DS_CENTER | DS_SETFONT
CAPTION "Port Forwarding Settings"
FONT 8, "Segoe UI"
LANGUAGE LANG_ENGLISH, SUBLANG_DEFAULT
BEGIN
    LTEXT "DMZ target IP (empty = this machine, allows all ports inbound from the VPN subnet):", -1, 10, 8, 280, 16
    EDITTEXT ID_EDT_PORTFWD_DMZ, 10, 25, 120, 13, ES_AUTOHSCROLL | WS_TABSTOP
    AUTOCHECKBOX "Reconnect automatically when connection drops", ID_CHK_PORTFWD_AUTORECONN, 10, 45, 280, 10
    LTEXT "Port forwarding rules (take precedence over DMZ):", -1, 10, 62, 280, 10
    CONTROL "", ID_LVW_PORTFWD, "SysListView32", LVS_REPORT | LVS_SHOWSELALWAYS | WS_BORDER | WS_TABSTOP, 10, 74, 280, 100
    LTEXT "Protocol:", -1, 10, 182, 40, 10
    COMBOBOX ID_CMB_PORTFWD_PROTO, 10, 193, 50, 40, CBS_DROPDOWNLIST | WS_TABSTOP
    LTEXT "Listen port:", -1, 70, 182, 55, 10
    EDITTEXT ID_EDT_PORTFWD_LISTEN, 70, 193, 55, 13, ES_AUTOHSCROLL | ES_NUMBER | WS_TABSTOP
    LTEXT "Target IP:", -1, 135, 182, 55, 10
    EDITTEXT ID_EDT_PORTFWD_TARGET_IP, 135, 193, 75, 13, ES_AUTOHSCROLL | WS_TABSTOP
    LTEXT "Target port:", -1, 220, 182, 55, 10
    EDITTEXT ID_EDT_PORTFWD_TARGET_PORT, 220, 193, 55, 13, ES_AUTOHSCROLL | ES_NUMBER | WS_TABSTOP
    PUSHBUTTON "Add", ID_BTN_PORTFWD_ADD, 10, 212, 60, 14, BS_PUSHBUTTON | WS_TABSTOP
    PUSHBUTTON "Delete", ID_BTN_PORTFWD_DEL, 80, 212, 60, 14, BS_PUSHBUTTON | WS_TABSTOP
    DEFPUSHBUTTON "OK", IDOK, 185, 232, 50, 14, BS_DEFPUSHBUTTON | WS_TABSTOP
    PUSHBUTTON "Cancel", IDCANCEL, 240, 232, 50, 14, BS_PUSHBUTTON | WS_TABSTOP
END
'''

dialog_zh = '''
/* 端口转发设置对话框 */
ID_DLG_PORTFWD DIALOGEX 6, 18, 300, 250
STYLE WS_POPUP | WS_VISIBLE | WS_CAPTION | WS_SYSMENU | DS_CENTER | DS_SETFONT
CAPTION "端口转发设置"
FONT 8, "Segoe UI"
LANGUAGE LANG_CHINESE, SUBLANG_CHINESE_SIMPLIFIED
BEGIN
    LTEXT "DMZ 目标 IP（留空 = 本机自己，放行 VPN 网段入站全端口）：", -1, 10, 8, 280, 16
    EDITTEXT ID_EDT_PORTFWD_DMZ, 10, 25, 120, 13, ES_AUTOHSCROLL | WS_TABSTOP
    AUTOCHECKBOX "断线后自动重连", ID_CHK_PORTFWD_AUTORECONN, 10, 45, 280, 10
    LTEXT "端口转发规则（优先于 DMZ 生效）：", -1, 10, 62, 280, 10
    CONTROL "", ID_LVW_PORTFWD, "SysListView32", LVS_REPORT | LVS_SHOWSELALWAYS | WS_BORDER | WS_TABSTOP, 10, 74, 280, 100
    LTEXT "协议:", -1, 10, 182, 40, 10
    COMBOBOX ID_CMB_PORTFWD_PROTO, 10, 193, 50, 40, CBS_DROPDOWNLIST | WS_TABSTOP
    LTEXT "外部端口:", -1, 70, 182, 55, 10
    EDITTEXT ID_EDT_PORTFWD_LISTEN, 70, 193, 55, 13, ES_AUTOHSCROLL | ES_NUMBER | WS_TABSTOP
    LTEXT "目标 IP:", -1, 135, 182, 55, 10
    EDITTEXT ID_EDT_PORTFWD_TARGET_IP, 135, 193, 75, 13, ES_AUTOHSCROLL | WS_TABSTOP
    LTEXT "目标端口:", -1, 220, 182, 55, 10
    EDITTEXT ID_EDT_PORTFWD_TARGET_PORT, 220, 193, 55, 13, ES_AUTOHSCROLL | ES_NUMBER | WS_TABSTOP
    PUSHBUTTON "添加", ID_BTN_PORTFWD_ADD, 10, 212, 60, 14, BS_PUSHBUTTON | WS_TABSTOP
    PUSHBUTTON "删除", ID_BTN_PORTFWD_DEL, 80, 212, 60, 14, BS_PUSHBUTTON | WS_TABSTOP
    DEFPUSHBUTTON "确定", IDOK, 185, 232, 50, 14, BS_DEFPUSHBUTTON | WS_TABSTOP
    PUSHBUTTON "取消", IDCANCEL, 240, 232, 50, 14, BS_PUSHBUTTON | WS_TABSTOP
END
'''

strings_en = (
    "    /* Port forwarding (TechSel fork) */\n"
    '    IDS_MENU_PORTFWD                "Port Forwarding\u2026"\n'
    '    IDS_PORTFWD_COL_PROTO           "Protocol"\n'
    '    IDS_PORTFWD_COL_LISTEN          "Listen Port"\n'
    '    IDS_PORTFWD_COL_TARGET_IP       "Target IP"\n'
    '    IDS_PORTFWD_COL_TARGET_PORT     "Target Port"\n'
    '    IDS_ERR_PORTFWD_PROTO           "Choose a protocol (TCP or UDP)."\n'
    '    IDS_ERR_PORTFWD_LISTEN_PORT     "The listen port must be between 1 and 65535."\n'
    '    IDS_ERR_PORTFWD_TARGET_IP       "The target is not a valid IPv4 address."\n'
    '    IDS_ERR_PORTFWD_TARGET_PORT     "The target port must be between 1 and 65535."\n'
    '    IDS_ERR_PORTFWD_DMZ_IP          "The DMZ target is not a valid IPv4 address. Leave it empty for DMZ-to-self."\n'
    '    IDS_ERR_PORTFWD_SAVE            "Saving the port forwarding settings failed."\n'
    '    IDS_NFO_ENGINE_INSTALL_ASK      "The OpenVPN engine was not detected on this machine.\\n\\nDownload and install OpenVPN %ls automatically?"\n'
    '    IDS_NFO_ENGINE_DOWNLOADING      "Downloading the OpenVPN %ls installer\u2026"\n'
    '    IDS_ERR_ENGINE_DOWNLOAD         "The OpenVPN installer could not be downloaded.\\nInstall OpenVPN Community manually from https://openvpn.net/community-downloads/ or place the MSI next to this program and retry."\n'
    '    IDS_ERR_ENGINE_INSTALL          "Installing OpenVPN failed (msiexec exit code %lu). Run the downloaded MSI manually and retry."\n'
    '    IDS_ERR_ENGINE_NOT_FOUND        "OpenVPN was installed, but openvpn.exe is still not found. Please check the installation."\n'
)

strings_zh = (
    "    /* 端口转发（TechSel fork） */\n"
    '    IDS_MENU_PORTFWD                "端口转发设置\u2026"\n'
    '    IDS_PORTFWD_COL_PROTO           "协议"\n'
    '    IDS_PORTFWD_COL_LISTEN          "外部端口"\n'
    '    IDS_PORTFWD_COL_TARGET_IP       "目标 IP"\n'
    '    IDS_PORTFWD_COL_TARGET_PORT     "目标端口"\n'
    '    IDS_ERR_PORTFWD_PROTO           "请选择协议（TCP 或 UDP）。"\n'
    '    IDS_ERR_PORTFWD_LISTEN_PORT     "外部端口应为 1-65535。"\n'
    '    IDS_ERR_PORTFWD_TARGET_IP       "目标 IP 不是有效的 IPv4 地址。"\n'
    '    IDS_ERR_PORTFWD_TARGET_PORT     "目标端口应为 1-65535。"\n'
    '    IDS_ERR_PORTFWD_DMZ_IP          "DMZ 目标不是有效的 IPv4 地址。DMZ=本机时请留空。"\n'
    '    IDS_ERR_PORTFWD_SAVE            "端口转发设置保存失败。"\n'
    '    IDS_NFO_ENGINE_INSTALL_ASK      "未检测到 OpenVPN 引擎。\\n\\n是否自动下载并安装 OpenVPN %ls？"\n'
    '    IDS_NFO_ENGINE_DOWNLOADING      "正在下载 OpenVPN %ls 安装包\u2026"\n'
    '    IDS_ERR_ENGINE_DOWNLOAD         "OpenVPN 安装包下载失败。\\n请手动安装 OpenVPN Community（https://openvpn.net/community-downloads/），或把 MSI 放到本程序同目录后重试。"\n'
    '    IDS_ERR_ENGINE_INSTALL          "OpenVPN 安装未成功（msiexec 退出码 %lu）。可手动双击安装包后重试。"\n'
    '    IDS_ERR_ENGINE_NOT_FOUND        "OpenVPN 已安装，但仍未找到 openvpn.exe，请检查安装。"\n'
)

p = 'res/openvpn-gui-res-en.rc'
s = io.open(p, encoding='utf-8', newline='').read()
idx = s.find('STRINGTABLE')
assert idx > 0
s = s[:idx] + dialog_en.strip('\n') + '\n\n' + s[idx:]
last = s.rindex('\nEND')
s = s[:last] + '\n' + strings_en + s[last:]
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('en.rc patched:', 'ID_DLG_PORTFWD' in s and 'IDS_ERR_ENGINE_NOT_FOUND' in s)

p = 'res/openvpn-gui-res-zh-hans.rc'
s = io.open(p, encoding='utf-8', newline='').read()
idx = s.find('STRINGTABLE')
assert idx > 0
s = s[:idx] + dialog_zh.strip('\n') + '\n\n' + s[idx:]
last = s.rindex('\nEND')
s = s[:last] + '\n' + strings_zh + s[last:]
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('zh-hans.rc patched:', 'ID_DLG_PORTFWD' in s and 'IDS_ERR_ENGINE_NOT_FOUND' in s)
