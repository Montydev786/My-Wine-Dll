/*
 * Recent file-name history (MRU) + autocomplete-while-typing helpers
 * shared by the legacy dialog (filedlg.c) and the Common Item Dialog (itemdlg.c).
 * LGPL 2.1 or later, same as Wine.
 */
#ifndef COMDLG32_MRU_H
#define COMDLG32_MRU_H

#include "shldisp.h"

#define MRU_KEY   L"Software\\Wine\\comdlg32\\RecentNames"
#define MRU_MAX   40

/* GUIDs defined locally so no extra import library symbol is needed */
static const GUID mru_clsid_autocomplete = {0x00bb2763,0x6a77,0x11d0,{0xa5,0x35,0x00,0xc0,0x4f,0xd7,0xd0,0x62}};
static const GUID mru_iid_autocomplete2  = {0xeac04bc0,0x3791,0x11d2,{0xbb,0x95,0x00,0x60,0x97,0x7b,0x46,0x4c}};
static const GUID mru_iid_enumstring     = {0x00000101,0x0000,0x0000,{0xc0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};
static const GUID mru_iid_unknown        = {0x00000000,0x0000,0x0000,{0xc0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};

static inline UINT mru_load(WCHAR names[MRU_MAX][MAX_PATH])
{
    HKEY key;
    UINT i, n = 0;

    if (RegOpenKeyExW(HKEY_CURRENT_USER, MRU_KEY, 0, KEY_READ, &key)) return 0;
    for (i = 0; i < MRU_MAX; i++)
    {
        WCHAR name[8];
        DWORD size = (MAX_PATH - 1) * sizeof(WCHAR), type;

        wsprintfW(name, L"%u", i);
        names[n][0] = 0;
        if (!RegQueryValueExW(key, name, NULL, &type, (BYTE *)names[n], &size) &&
            type == REG_SZ && names[n][0])
        {
            names[n][MAX_PATH - 1] = 0;
            n++;
        }
    }
    RegCloseKey(key);
    return n;
}

static inline void mru_add(const WCHAR *text)
{
    static WCHAR names[MRU_MAX][MAX_PATH];
    HKEY key;
    UINT i, n, j;

    if (!text || !text[0] || lstrlenW(text) >= MAX_PATH) return;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, MRU_KEY, 0, NULL, 0, KEY_READ | KEY_WRITE, NULL, &key, NULL)) return;
    RegCloseKey(key);

    n = mru_load(names);
    for (i = 0; i < n; i++)
    {
        if (!lstrcmpiW(names[i], text))
        {
            for (j = i; j + 1 < n; j++) lstrcpyW(names[j], names[j + 1]);
            n--;
            break;
        }
    }
    if (n >= MRU_MAX) n = MRU_MAX - 1;
    for (i = n; i > 0; i--) lstrcpyW(names[i], names[i - 1]);
    lstrcpyW(names[0], text);
    n++;

    if (RegCreateKeyExW(HKEY_CURRENT_USER, MRU_KEY, 0, NULL, 0, KEY_WRITE, NULL, &key, NULL)) return;
    for (i = 0; i < n; i++)
    {
        WCHAR name[8];
        wsprintfW(name, L"%u", i);
        RegSetValueExW(key, name, 0, REG_SZ, (BYTE *)names[i], (lstrlenW(names[i]) + 1) * sizeof(WCHAR));
    }
    RegCloseKey(key);
}

/* Save what is typed in the file-name edit control (skips wildcards / multi-select lists) */
static inline void mru_remember_edit(HWND hedit)
{
    WCHAR buf[MAX_PATH];
    int len;

    if (!hedit) return;
    len = GetWindowTextW(hedit, buf, ARRAY_SIZE(buf));
    if (len <= 0) return;
    if (buf[0] == '"' || wcschr(buf, '*') || wcschr(buf, '?')) return;
    mru_add(buf);
}

struct mru_enum
{
    IEnumString IEnumString_iface;
    LONG ref;
    UINT count, pos;
    WCHAR names[MRU_MAX][MAX_PATH];
};

static inline struct mru_enum *impl_from_mru(IEnumString *iface)
{
    return CONTAINING_RECORD(iface, struct mru_enum, IEnumString_iface);
}

static HRESULT WINAPI mru_QueryInterface(IEnumString *iface, REFIID riid, void **ppv)
{
    if (IsEqualGUID(riid, &mru_iid_unknown) || IsEqualGUID(riid, &mru_iid_enumstring))
    {
        *ppv = iface;
        IEnumString_AddRef(iface);
        return S_OK;
    }
    *ppv = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI mru_AddRef(IEnumString *iface)
{
    return InterlockedIncrement(&impl_from_mru(iface)->ref);
}

static ULONG WINAPI mru_Release(IEnumString *iface)
{
    struct mru_enum *This = impl_from_mru(iface);
    LONG ref = InterlockedDecrement(&This->ref);
    if (!ref) HeapFree(GetProcessHeap(), 0, This);
    return ref;
}

static HRESULT WINAPI mru_Next(IEnumString *iface, ULONG celt, LPOLESTR *rgelt, ULONG *fetched)
{
    struct mru_enum *This = impl_from_mru(iface);
    ULONG got = 0;

    while (got < celt && This->pos < This->count)
    {
        UINT len = (lstrlenW(This->names[This->pos]) + 1) * sizeof(WCHAR);
        WCHAR *str = CoTaskMemAlloc(len);
        if (!str) break;
        memcpy(str, This->names[This->pos], len);
        rgelt[got++] = str;
        This->pos++;
    }
    if (fetched) *fetched = got;
    return got == celt ? S_OK : S_FALSE;
}

static HRESULT WINAPI mru_Skip(IEnumString *iface, ULONG celt)
{
    struct mru_enum *This = impl_from_mru(iface);
    This->pos = min(This->pos + celt, This->count);
    return S_OK;
}

static HRESULT WINAPI mru_Reset(IEnumString *iface)
{
    struct mru_enum *This = impl_from_mru(iface);
    /* reload so names saved by another dialog show up immediately */
    This->count = mru_load(This->names);
    This->pos = 0;
    return S_OK;
}

static HRESULT WINAPI mru_Clone(IEnumString *iface, IEnumString **out)
{
    *out = NULL;
    return E_NOTIMPL;
}

static const IEnumStringVtbl mru_vtbl =
{
    mru_QueryInterface, mru_AddRef, mru_Release,
    mru_Next, mru_Skip, mru_Reset, mru_Clone
};

/* Attach the recent-names dropdown to an edit control */
static inline void mru_setup_autocomplete(HWND hedit)
{
    struct mru_enum *list;
    IAutoComplete2 *ac = NULL;
    HRESULT hr;

    if (!hedit) return;
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);

    list = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*list));
    if (!list) return;
    list->IEnumString_iface.lpVtbl = &mru_vtbl;
    list->ref = 1;
    list->count = mru_load(list->names);

    hr = CoCreateInstance(&mru_clsid_autocomplete, NULL, CLSCTX_INPROC_SERVER,
                          &mru_iid_autocomplete2, (void **)&ac);
    if (SUCCEEDED(hr) && ac)
    {
        IAutoComplete2_SetOptions(ac, ACO_AUTOSUGGEST | ACO_AUTOAPPEND | ACO_UPDOWNKEYDROPSLIST);
        IAutoComplete2_Init(ac, hedit, (IUnknown *)&list->IEnumString_iface, NULL, NULL);
        IAutoComplete2_Release(ac);
    }
    IEnumString_Release(&list->IEnumString_iface);
}

#endif /* COMDLG32_MRU_H */
