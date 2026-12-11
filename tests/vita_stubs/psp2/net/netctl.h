#pragma once

constexpr int SCE_NETCTL_STATE_CONNECTED = 3;
constexpr int SCE_NETCTL_INFO_GET_IP_ADDRESS = 14;
union SceNetCtlInfo
{
    char ip_address[16];
};
extern "C" int sceNetCtlInit();
extern "C" int sceNetCtlTerm();
extern "C" int sceNetCtlInetGetState(int* state);
extern "C" int sceNetCtlInetGetInfo(int code, SceNetCtlInfo* info);