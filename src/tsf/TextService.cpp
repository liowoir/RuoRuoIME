#include "TextService.h"

#include <shellapi.h>
#include <wrl/client.h>

#include <new>

#include "DisplayAttribute.h"
#include "Globals.h"
#include "LangBarButton.h"

namespace rrtsf {

namespace {

// 包一個 lambda 的 edit session；持有 owner 的參考避免執行前被釋放
class EditSession : public ITfEditSession {
public:
    EditSession(IUnknown* owner, std::function<HRESULT(TfEditCookie)> fn) : owner_(owner), fn_(std::move(fn)) {
        owner_->AddRef();
        DllAddRef();
    }
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_INVALIDARG;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_ITfEditSession)) {
            *ppv = static_cast<ITfEditSession*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&ref_); }
    STDMETHODIMP_(ULONG) Release() override {
        LONG r = InterlockedDecrement(&ref_);
        if (r == 0) delete this;
        return r;
    }
    STDMETHODIMP DoEditSession(TfEditCookie ec) override {
        try {
            return fn_(ec);
        } catch (...) {
            return E_FAIL;
        }
    }

private:
    ~EditSession() {
        owner_->Release();
        DllRelease();
    }
    LONG ref_ = 1;
    IUnknown* owner_;
    std::function<HRESULT(TfEditCookie)> fn_;
};

HRESULT RunEditSession(IUnknown* owner, ITfContext* pic, TfClientId id, DWORD flags,
                       std::function<HRESULT(TfEditCookie)> fn) {
    if (!pic) return E_INVALIDARG;
    EditSession* es = new (std::nothrow) EditSession(owner, std::move(fn));
    if (!es) return E_OUTOFMEMORY;
    HRESULT hrSession = S_OK;
    HRESULT hr = pic->RequestEditSession(id, es, flags, &hrSession);
    es->Release();
    return FAILED(hr) ? hr : hrSession;
}

bool GetCompartmentDword(IUnknown* owner, REFGUID guid, DWORD& value) {
    if (!owner) return false;
    ITfCompartmentMgr* mgr = nullptr;
    if (FAILED(owner->QueryInterface(IID_ITfCompartmentMgr, reinterpret_cast<void**>(&mgr)))) return false;
    bool ok = false;
    ITfCompartment* comp = nullptr;
    if (SUCCEEDED(mgr->GetCompartment(guid, &comp))) {
        VARIANT v;
        VariantInit(&v);
        if (comp->GetValue(&v) == S_OK && v.vt == VT_I4) {
            value = (DWORD)v.lVal;
            ok = true;
        }
        VariantClear(&v);
        comp->Release();
    }
    mgr->Release();
    return ok;
}

}  // namespace

TextService::TextService() {
    DllAddRef();
    cand_.onPickCell = [this](int row, int col) {
        engine_.PickGridCell(row, col);
        if (lastContext_) UpdateUI(lastContext_, false);
    };
    cand_.onPick = [this](int index) {
        engine_.SelectCandidate(index);
        if (lastContext_) UpdateUI(lastContext_, false);
    };
}

TextService::~TextService() { DllRelease(); }

STDMETHODIMP TextService::QueryInterface(REFIID riid, void** ppv) {
    if (!ppv) return E_INVALIDARG;
    *ppv = nullptr;
    if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_ITfTextInputProcessor) ||
        IsEqualIID(riid, IID_ITfTextInputProcessorEx))
        *ppv = static_cast<ITfTextInputProcessorEx*>(this);
    else if (IsEqualIID(riid, IID_ITfThreadMgrEventSink))
        *ppv = static_cast<ITfThreadMgrEventSink*>(this);
    else if (IsEqualIID(riid, IID_ITfKeyEventSink))
        *ppv = static_cast<ITfKeyEventSink*>(this);
    else if (IsEqualIID(riid, IID_ITfCompositionSink))
        *ppv = static_cast<ITfCompositionSink*>(this);
    else if (IsEqualIID(riid, IID_ITfDisplayAttributeProvider))
        *ppv = static_cast<ITfDisplayAttributeProvider*>(this);
    else if (IsEqualIID(riid, IID_ITfThreadFocusSink))
        *ppv = static_cast<ITfThreadFocusSink*>(this);
    else if (IsEqualIID(riid, IID_ITfCompartmentEventSink))
        *ppv = static_cast<ITfCompartmentEventSink*>(this);
    else if (IsEqualIID(riid, IID_ITfFnConfigure) || IsEqualIID(riid, IID_ITfFunction))
        *ppv = static_cast<ITfFnConfigure*>(this);
    if (!*ppv) return E_NOINTERFACE;
    AddRef();
    return S_OK;
}

STDMETHODIMP_(ULONG) TextService::AddRef() { return InterlockedIncrement(&ref_); }

STDMETHODIMP_(ULONG) TextService::Release() {
    LONG r = InterlockedDecrement(&ref_);
    if (r == 0) delete this;
    return r;
}

STDMETHODIMP TextService::ActivateEx(ITfThreadMgr* tm, TfClientId id, DWORD) {
    try {
        threadMgr_ = tm;
        threadMgr_->AddRef();
        clientId_ = id;

        ITfSource* src = nullptr;
        if (SUCCEEDED(tm->QueryInterface(IID_ITfSource, reinterpret_cast<void**>(&src)))) {
            src->AdviseSink(IID_ITfThreadMgrEventSink, static_cast<ITfThreadMgrEventSink*>(this), &threadMgrCookie_);
            src->AdviseSink(IID_ITfThreadFocusSink, static_cast<ITfThreadFocusSink*>(this), &threadFocusCookie_);
            src->Release();
        }
        ITfKeystrokeMgr* ks = nullptr;
        if (SUCCEEDED(tm->QueryInterface(IID_ITfKeystrokeMgr, reinterpret_cast<void**>(&ks)))) {
            keySinkAdvised_ = SUCCEEDED(ks->AdviseKeyEventSink(id, static_cast<ITfKeyEventSink*>(this), TRUE));
            // Alt+` 開符號表（Alt 組合鍵要用 preserved key 才收得到）
            TF_PRESERVEDKEY pk{VK_OEM_3, TF_MOD_ALT};
            const wchar_t desc[] = L"若若輸入法符號表";
            symbolKeyPreserved_ = SUCCEEDED(ks->PreserveKey(id, GUID_RuoRuoPreservedSymbol, &pk, desc, (ULONG)wcslen(desc)));
            // 修復快捷鍵（預設 Ctrl+Alt+R，可在設定改）
            rr::Settings cfg;
            cfg.Load(UserDataDir() + L"\\settings.ini");
            auto toKey = [](const std::wstring& text, const wchar_t* fallback) {
                unsigned vk = 0, mods = 0;
                if (!rr::ParseHotkey(text, vk, mods)) rr::ParseHotkey(fallback, vk, mods);
                TF_PRESERVEDKEY k{};
                k.uVKey = vk;
                k.uModifiers = ((mods & MOD_CONTROL) ? TF_MOD_CONTROL : 0) | ((mods & MOD_ALT) ? TF_MOD_ALT : 0) |
                               ((mods & MOD_SHIFT) ? TF_MOD_SHIFT : 0);
                return k;
            };
            repairKey_ = toKey(cfg.repairHotkey, L"Ctrl+Alt+R");
            repairHotkeyText_ = cfg.repairHotkey;
            settingsHotkeyText_ = cfg.settingsHotkey;
            const wchar_t rdesc[] = L"若若輸入法修復";
            repairKeyPreserved_ =
                SUCCEEDED(ks->PreserveKey(id, GUID_RuoRuoPreservedRepair, &repairKey_, rdesc, (ULONG)wcslen(rdesc)));
            // 開設定快捷鍵（預設 Ctrl+Alt+S）；跟修復鍵相同時不註冊，修復優先
            settingsKey_ = toKey(cfg.settingsHotkey, L"Ctrl+Alt+S");
            if (settingsKey_.uVKey != repairKey_.uVKey || settingsKey_.uModifiers != repairKey_.uModifiers) {
                const wchar_t sdesc[] = L"若若輸入法設定";
                settingsKeyPreserved_ = SUCCEEDED(
                    ks->PreserveKey(id, GUID_RuoRuoPreservedSettings, &settingsKey_, sdesc, (ULONG)wcslen(sdesc)));
            }
            ks->Release();
        }
        // 監看「輸入法開/關」：被程式或 Ctrl+空白鍵 關掉時，工作列跟著顯示「英」
        ITfCompartmentMgr* cm = nullptr;
        if (SUCCEEDED(tm->QueryInterface(IID_ITfCompartmentMgr, reinterpret_cast<void**>(&cm)))) {
            ITfCompartment* comp = nullptr;
            if (SUCCEEDED(cm->GetCompartment(GUID_COMPARTMENT_KEYBOARD_OPENCLOSE, &comp))) {
                ITfSource* csrc = nullptr;
                if (SUCCEEDED(comp->QueryInterface(IID_ITfSource, reinterpret_cast<void**>(&csrc)))) {
                    csrc->AdviseSink(IID_ITfCompartmentEventSink, static_cast<ITfCompartmentEventSink*>(this),
                                     &openCloseCookie_);
                    csrc->Release();
                }
                comp->Release();
            }
            cm->Release();
        }
        ITfCategoryMgr* cat = nullptr;
        if (SUCCEEDED(CoCreateInstance(CLSID_TF_CategoryMgr, nullptr, CLSCTX_INPROC_SERVER, IID_ITfCategoryMgr,
                                       reinterpret_cast<void**>(&cat)))) {
            cat->RegisterGUID(GUID_RuoRuoDisplayAttributeInput, &attrAtom_);
            cat->RegisterGUID(GUID_RuoRuoDisplayAttributeTarget, &attrAtomTarget_);
            cat->Release();
        }

        engine_.Init(SharedDictionary(), UserDataDir(), ModuleDir());

        enum : UINT { kMenuToggle = 1, kMenuSettings, kMenuRepair, kMenuVersion };
        langBar_ = new (std::nothrow) LangBarButton(
            [this] { return IsChinese(); },
            [this] {
                ITfContext* pic = FocusedContext();
                ToggleMode(pic, true);
                if (pic) pic->Release();
            },
            [this] {
                std::vector<LangBarMenuItem> items;
                items.push_back({kMenuSettings, L"開啟設定\t" + settingsHotkeyText_});
                items.push_back({kMenuRepair, L"修復輸入法\t" + repairHotkeyText_});
                items.push_back({kMenuToggle, IsChinese() ? L"切換到英數\tShift" : L"切換到中文\tShift"});
                items.push_back({0, L""});
                items.push_back({kMenuVersion, std::wstring(L"若若輸入法 ") + kVersion, true});
                return items;
            },
            [this](UINT id) {
                ITfContext* pic = FocusedContext();
                if (id == kMenuSettings) LaunchSettings(nullptr);
                else if (id == kMenuRepair) Repair(pic);
                else if (id == kMenuToggle) ToggleMode(pic, true);
                if (pic) pic->Release();
            });
        if (langBar_) {
            ITfLangBarItemMgr* lbm = nullptr;
            if (SUCCEEDED(tm->QueryInterface(IID_ITfLangBarItemMgr, reinterpret_cast<void**>(&lbm)))) {
                lbm->AddItem(langBar_);
                lbm->Release();
            }
        }
        SetOpenCloseCompartment(true);
        return S_OK;
    } catch (...) {
        Deactivate();
        return E_FAIL;
    }
}

STDMETHODIMP TextService::Deactivate() {
    try {
        FinishComposition();
        cand_.Destroy();
        if (langBar_) {
            ITfLangBarItemMgr* lbm = nullptr;
            if (threadMgr_ && SUCCEEDED(threadMgr_->QueryInterface(IID_ITfLangBarItemMgr, reinterpret_cast<void**>(&lbm)))) {
                lbm->RemoveItem(langBar_);
                lbm->Release();
            }
            langBar_->Release();
            langBar_ = nullptr;
        }
        if (threadMgr_) {
            ITfSource* src = nullptr;
            if (SUCCEEDED(threadMgr_->QueryInterface(IID_ITfSource, reinterpret_cast<void**>(&src)))) {
                if (threadMgrCookie_ != TF_INVALID_COOKIE) src->UnadviseSink(threadMgrCookie_);
                if (threadFocusCookie_ != TF_INVALID_COOKIE) src->UnadviseSink(threadFocusCookie_);
                src->Release();
            }
            if (openCloseCookie_ != TF_INVALID_COOKIE) {
                ITfCompartmentMgr* cm = nullptr;
                if (SUCCEEDED(threadMgr_->QueryInterface(IID_ITfCompartmentMgr, reinterpret_cast<void**>(&cm)))) {
                    ITfCompartment* comp = nullptr;
                    if (SUCCEEDED(cm->GetCompartment(GUID_COMPARTMENT_KEYBOARD_OPENCLOSE, &comp))) {
                        ITfSource* csrc = nullptr;
                        if (SUCCEEDED(comp->QueryInterface(IID_ITfSource, reinterpret_cast<void**>(&csrc)))) {
                            csrc->UnadviseSink(openCloseCookie_);
                            csrc->Release();
                        }
                        comp->Release();
                    }
                    cm->Release();
                }
            }
            if (keySinkAdvised_) {
                ITfKeystrokeMgr* ks = nullptr;
                if (SUCCEEDED(threadMgr_->QueryInterface(IID_ITfKeystrokeMgr, reinterpret_cast<void**>(&ks)))) {
                    ks->UnadviseKeyEventSink(clientId_);
                    if (symbolKeyPreserved_) {
                        TF_PRESERVEDKEY pk{VK_OEM_3, TF_MOD_ALT};
                        ks->UnpreserveKey(GUID_RuoRuoPreservedSymbol, &pk);
                    }
                    if (repairKeyPreserved_) ks->UnpreserveKey(GUID_RuoRuoPreservedRepair, &repairKey_);
                    if (settingsKeyPreserved_) ks->UnpreserveKey(GUID_RuoRuoPreservedSettings, &settingsKey_);
                    ks->Release();
                }
            }
            threadMgr_->Release();
        }
    } catch (...) {
    }
    threadMgrCookie_ = threadFocusCookie_ = TF_INVALID_COOKIE;
    keySinkAdvised_ = false;
    symbolKeyPreserved_ = repairKeyPreserved_ = settingsKeyPreserved_ = false;
    openCloseCookie_ = TF_INVALID_COOKIE;
    threadMgr_ = nullptr;
    SetLastContext(nullptr);
    clientId_ = TF_CLIENTID_NULL;
    return S_OK;
}

// ---------------------------------------------------------------- 按鍵

bool TextService::KeyboardUsable(ITfContext* pic) const {
    if (!pic) return false;
    DWORD v = 0;
    if (GetCompartmentDword(threadMgr_, GUID_COMPARTMENT_KEYBOARD_OPENCLOSE, v) && v == 0) return false;
    if (GetCompartmentDword(pic, GUID_COMPARTMENT_KEYBOARD_DISABLED, v) && v) return false;
    if (GetCompartmentDword(pic, GUID_COMPARTMENT_EMPTYCONTEXT, v) && v) return false;
    return true;
}

rr::KeyEvent TextService::MakeKey(WPARAM wp, LPARAM lp) const {
    rr::KeyEvent k;
    k.vk = (unsigned)wp;
    k.shift = GetKeyState(VK_SHIFT) < 0;
    k.ctrl = GetKeyState(VK_CONTROL) < 0;
    k.alt = GetKeyState(VK_MENU) < 0;
    k.capsLock = (GetKeyState(VK_CAPITAL) & 1) != 0;
    BYTE state[256];
    if (GetKeyboardState(state)) {
        wchar_t buf[4] = {};
        // flag 4：不改變鍵盤 dead-key 狀態
        int n = ToUnicodeEx((UINT)wp, (UINT)((lp >> 16) & 0xFF), state, buf, 4, 4, GetKeyboardLayout(0));
        if (n == 1) k.ch = buf[0];
    }
    return k;
}

void TextService::TrackShift(WPARAM wp, bool down) {
    if (!down) return;
    if (wp == VK_SHIFT) {
        if (!shiftPending_) shiftDownTick_ = GetTickCount();
        shiftPending_ = GetKeyState(VK_CONTROL) >= 0 && GetKeyState(VK_MENU) >= 0;
    } else {
        shiftPending_ = false;  // Shift 搭配其他鍵就不是切換
    }
}

STDMETHODIMP TextService::OnTestKeyDown(ITfContext* pic, WPARAM wp, LPARAM lp, BOOL* eaten) {
    if (!eaten) return E_INVALIDARG;
    *eaten = FALSE;
    try {
        TrackShift(wp, true);
        if (!KeyboardUsable(pic)) return S_OK;
        rr::KeyEvent k = MakeKey(wp, lp);
        if (FlushPending() && !k.ctrl && !k.alt && k.ch >= 0x20) {
            *eaten = TRUE;
            return S_OK;
        }
        *eaten = engine_.TestKey(k) ? TRUE : FALSE;
    } catch (...) {
        *eaten = FALSE;
    }
    return S_OK;
}

STDMETHODIMP TextService::OnKeyDown(ITfContext* pic, WPARAM wp, LPARAM lp, BOOL* eaten) {
    if (!eaten) return E_INVALIDARG;
    *eaten = FALSE;
    try {
        TrackShift(wp, true);
        if (!KeyboardUsable(pic)) return S_OK;
        rr::KeyEvent k = MakeKey(wp, lp);
        if (FlushPending() && !k.ctrl && !k.alt && k.ch >= 0x20) {
            // 剛切到英文、中文還沒寫進程式（程式不准同步寫入時會發生）：英文接在中文後面一起送
            engine_.TypeThrough(k.ch);
            *eaten = TRUE;
            UpdateUI(pic, true);
            return S_OK;
        }
        if (engine_.ProcessKey(k)) {
            *eaten = TRUE;
            UpdateUI(pic, true);
        }
    } catch (...) {
        // 不管發生什麼事都不能讓宿主程式掛掉：清空狀態，把鍵交還給程式
        engine_.Reset();
        cand_.Hide();
        *eaten = FALSE;
    }
    return S_OK;
}

STDMETHODIMP TextService::OnTestKeyUp(ITfContext* pic, WPARAM wp, LPARAM, BOOL* eaten) {
    if (!eaten) return E_INVALIDARG;
    *eaten = FALSE;
    if (wp == VK_SHIFT && shiftPending_ && pic) {
        if (GetTickCount() - shiftDownTick_ < 1000) *eaten = TRUE;
        else shiftPending_ = false;
    }
    return S_OK;
}

STDMETHODIMP TextService::OnKeyUp(ITfContext* pic, WPARAM wp, LPARAM, BOOL* eaten) {
    if (!eaten) return E_INVALIDARG;
    *eaten = FALSE;
    if (wp == VK_SHIFT && shiftPending_) {
        shiftPending_ = false;
        if (GetTickCount() - shiftDownTick_ < 1000) {
            try {
                ToggleMode(pic);
            } catch (...) {
            }
            *eaten = TRUE;
        }
    }
    return S_OK;
}

STDMETHODIMP TextService::OnPreservedKey(ITfContext* pic, REFGUID guid, BOOL* eaten) {
    if (!eaten) return E_INVALIDARG;
    *eaten = FALSE;
    // 修復鍵不檢查 KeyboardUsable：最常見的壞掉狀態就是輸入法被關掉（OPENCLOSE = 0）
    if (IsEqualGUID(guid, GUID_RuoRuoPreservedRepair)) {
        try {
            Repair(pic);
        } catch (...) {
        }
        *eaten = TRUE;
        return S_OK;
    }
    if (IsEqualGUID(guid, GUID_RuoRuoPreservedSettings)) {
        LaunchSettings(nullptr);
        *eaten = TRUE;
        return S_OK;
    }
    if (!IsEqualGUID(guid, GUID_RuoRuoPreservedSymbol) || !KeyboardUsable(pic)) return S_OK;
    try {
        engine_.OpenSymbolTable();
        UpdateUI(pic, true);
        *eaten = TRUE;
    } catch (...) {
        engine_.Reset();
        cand_.Hide();
    }
    return S_OK;
}

void TextService::ToggleMode(ITfContext* pic, bool allowReopen) {
    if (!OpenCloseOn()) {
        if (!allowReopen) return;  // Shift：輸入法被關掉時什麼都不做
        // 點工作列「中/英」：打開輸入法並回到中文
        SetOpenCloseCompartment(true);
        engine_.SetChineseMode(true);
    } else {
        engine_.SetChineseMode(!engine_.ChineseMode());
        if (!engine_.ChineseMode()) toggleTick_ = GetTickCount();
    }
    if (langBar_) langBar_->Update();
    if (pic) UpdateUI(pic, true, engine_.ChineseMode() ? L"中" : L"英");
}

bool TextService::OpenCloseOn() const {
    DWORD v = 1;
    return !(GetCompartmentDword(threadMgr_, GUID_COMPARTMENT_KEYBOARD_OPENCLOSE, v) && v == 0);
}

STDMETHODIMP TextService::OnChange(REFGUID guid) {
    if (IsEqualGUID(guid, GUID_COMPARTMENT_KEYBOARD_OPENCLOSE)) {
        if (!OpenCloseOn()) {
            // 被關掉時把組字收尾，避免殘留
            try {
                FinishComposition();
            } catch (...) {
            }
        }
        if (langBar_) langBar_->Update();
    }
    return S_OK;
}

void TextService::LogState(ITfContext* pic, const wchar_t* reason) {
    std::wstring dir = UserDataDir();
    if (dir.empty()) return;
    DWORD openClose = 99, disabled = 99, empty = 99;
    GetCompartmentDword(threadMgr_, GUID_COMPARTMENT_KEYBOARD_OPENCLOSE, openClose);
    if (pic) {
        GetCompartmentDword(pic, GUID_COMPARTMENT_KEYBOARD_DISABLED, disabled);
        GetCompartmentDword(pic, GUID_COMPARTMENT_EMPTYCONTEXT, empty);
    }
    wchar_t exe[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    const wchar_t* exeName = wcsrchr(exe, L'\\') ? wcsrchr(exe, L'\\') + 1 : exe;
    SYSTEMTIME t;
    GetLocalTime(&t);
    const rr::Dictionary* dict = SharedDictionary();
    wchar_t line[1024];
    swprintf(line, 1024,
             L"%04d-%02d-%02d %02d:%02d:%02d v%s %s pid=%lu %s: chinese=%d composing=%d composition=%d cand=%d "
             L"pending=%d openclose=%lu disabled=%lu emptyctx=%lu pic=%d keysink=%d dict=%d shiftPending=%d",
             t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, kVersion, exeName, GetCurrentProcessId(),
             reason, engine_.ChineseMode(), engine_.IsComposing(), composition_ != nullptr, engine_.CandidatesOpen(),
             engine_.HasPendingCommit(), openClose, disabled, empty, pic != nullptr, keySinkAdvised_,
             dict && dict->IsOpen(), shiftPending_);
    rr::AppendLine(dir + L"\\repair.log", line);
}

void TextService::Repair(ITfContext* pic) {
    LogState(pic, L"repair");
    // 1. 殘留的組字：保留已經在畫面上的字，只把組字狀態結束
    if (composition_) {
        Microsoft::WRL::ComPtr<ITfComposition> comp;
        comp.Attach(composition_);
        composition_ = nullptr;
        ITfRange* range = nullptr;
        ITfContext* ctx = nullptr;
        if (SUCCEEDED(comp->GetRange(&range))) {
            range->GetContext(&ctx);
            range->Release();
        }
        if (ctx) {
            const TfGuidAtom atom = attrAtom_;
            RunEditSession(static_cast<ITfTextInputProcessorEx*>(this), ctx, clientId_,
                           TF_ES_READWRITE | TF_ES_ASYNCDONTCARE,
                           [comp, atom, ref = Microsoft::WRL::ComPtr<ITfContext>(ctx)](TfEditCookie ec) {
                               ITfRange* r = nullptr;
                               if (SUCCEEDED(comp->GetRange(&r))) {
                                   ITfProperty* prop = nullptr;
                                   if (atom != TF_INVALID_GUIDATOM &&
                                       SUCCEEDED(ref->GetProperty(GUID_PROP_ATTRIBUTE, &prop))) {
                                       prop->Clear(ec, r);
                                       prop->Release();
                                   }
                                   r->Release();
                               }
                               comp->EndComposition(ec);
                               return S_OK;
                           });
            ctx->Release();
        }
    }
    // 2. 狀態歸零、重新讀設定與使用者資料、詞庫沒開成功就重開
    shiftPending_ = false;
    toggleTick_ = 0;
    SharedDictionary();
    engine_.ForceReload();
    engine_.SetChineseMode(true);
    SetOpenCloseCompartment(true);
    // 3. 候選窗重建、工作列更新、提示
    cand_.Destroy();
    if (langBar_) langBar_->Update();
    if (pic) UpdateUI(pic, false, L"若若輸入法已重新整理");
}

// ---------------------------------------------------------------- 組字區

void TextService::SetLastContext(ITfContext* pic) {
    if (pic == lastContext_) return;
    if (pic) pic->AddRef();
    if (lastContext_) lastContext_->Release();
    lastContext_ = pic;
}

void TextService::UpdateUI(ITfContext* pic, bool sync, const std::wstring& flash) {
    if (!pic) return;
    SetLastContext(pic);
    pic->AddRef();
    DWORD flags = TF_ES_READWRITE | (sync ? TF_ES_SYNC : TF_ES_ASYNCDONTCARE);
    HRESULT hr = RunEditSession(static_cast<ITfTextInputProcessorEx*>(this), pic, clientId_, flags,
                                [this, ref = Microsoft::WRL::ComPtr<ITfContext>(pic), flash](TfEditCookie ec) {
                                    return DoUpdate(ec, ref.Get(), flash);
                                });
    if (FAILED(hr) && sync) {
        // 有些程式不允許同步編輯，退回非同步
        RunEditSession(static_cast<ITfTextInputProcessorEx*>(this), pic, clientId_,
                       TF_ES_READWRITE | TF_ES_ASYNCDONTCARE,
                       [this, ref = Microsoft::WRL::ComPtr<ITfContext>(pic), flash](TfEditCookie ec) {
                                    return DoUpdate(ec, ref.Get(), flash);
                                });
    }
    pic->Release();
}

HRESULT TextService::DoUpdate(TfEditCookie ec, ITfContext* pic, const std::wstring& flash) {
    const std::wstring commit = engine_.TakeCommit();
    const std::wstring comp = engine_.Composition();
    const int caret = engine_.Caret();

    if (!commit.empty()) {
        if (!composition_) StartComposition(ec, pic);
        if (composition_) {
            ITfRange* range = nullptr;
            if (SUCCEEDED(composition_->GetRange(&range))) {
                range->SetText(ec, TF_ST_CORRECTION, commit.c_str(), (LONG)commit.size());
                range->Release();
            }
            EndComposition(ec, pic);
        } else {
            ITfInsertAtSelection* ias = nullptr;
            if (SUCCEEDED(pic->QueryInterface(IID_ITfInsertAtSelection, reinterpret_cast<void**>(&ias)))) {
                ITfRange* range = nullptr;
                if (SUCCEEDED(ias->InsertTextAtSelection(ec, 0, commit.c_str(), (LONG)commit.size(), &range)) && range)
                    range->Release();
                ias->Release();
            }
        }
    }

    if (!comp.empty()) {
        if (!composition_) StartComposition(ec, pic);
        if (composition_) {
            ITfRange* range = nullptr;
            if (SUCCEEDED(composition_->GetRange(&range))) {
                range->SetText(ec, TF_ST_CORRECTION, comp.c_str(), (LONG)comp.size());
                SetAttribute(ec, pic, range, true);
                int selStart = 0, selEnd = 0;
                if (engine_.Selection(selStart, selEnd)) {
                    ITfRange* selRange = nullptr;
                    if (SUCCEEDED(range->Clone(&selRange))) {
                        LONG moved = 0;
                        selRange->ShiftEnd(ec, selEnd - (LONG)comp.size(), &moved, nullptr);
                        selRange->ShiftStart(ec, selStart, &moved, nullptr);
                        SetAttribute(ec, pic, selRange, true, attrAtomTarget_);
                        selRange->Release();
                    }
                }
                ITfRange* caretRange = nullptr;
                if (SUCCEEDED(range->Clone(&caretRange))) {
                    LONG moved = 0;
                    caretRange->Collapse(ec, TF_ANCHOR_START);
                    caretRange->ShiftStart(ec, caret, &moved, nullptr);
                    caretRange->Collapse(ec, TF_ANCHOR_START);
                    TF_SELECTION sel{};
                    sel.range = caretRange;
                    sel.style.ase = TF_AE_NONE;
                    sel.style.fInterimChar = FALSE;
                    pic->SetSelection(ec, 1, &sel);
                    caretRange->Release();
                }
                range->Release();
            }
        }
    } else if (composition_) {
        ITfRange* range = nullptr;
        if (SUCCEEDED(composition_->GetRange(&range))) {
            range->SetText(ec, 0, L"", 0);
            range->Release();
        }
        EndComposition(ec, pic);
    }

    std::wstring notice = flash.empty() ? engine_.TakeNotice() : flash;
    const std::wstring& hint = engine_.Hint();
    const rr::Settings& cfg = engine_.Config();
    const CandidateStyle style{cfg.candFontSize, cfg.candVertical, cfg.darkTheme};
    RECT rc{};
    const bool needRect = engine_.CandidatesOpen() || !notice.empty() || !hint.empty();
    if (needRect && CaretRect(ec, pic, caret, rc)) {
        if (engine_.GridOpen()) {
            const auto& all = engine_.GridRows();
            const int start = engine_.GridPageStart();
            std::vector<GridRow> rows;
            for (int i = start; i < (int)all.size() && i < start + rr::Engine::kGridRows; ++i)
                rows.push_back({all[i].label, all[i].cells});
            cand_.ShowGrid(rows, start, (int)all.size(), engine_.GridSelection(), rr::Engine::kGridCols,
                           engine_.CandidateTitle(), engine_.GridExpandable(), rc, style);
        } else if (engine_.CandidatesOpen())
            cand_.Show(engine_.Candidates(), engine_.CandidatePageStart(), engine_.PageSize(),
                       engine_.CandidateSelection(), engine_.CandidateTitle(), engine_.CandidateNumbered(), rc, style);
        else if (!notice.empty())
            cand_.Flash(notice, rc, style);
        else
            cand_.ShowHint(L"→ " + hint, rc, style);
    } else if (!needRect) {
        cand_.HideUnlessFlashing();
    }
    return S_OK;
}

bool TextService::StartComposition(TfEditCookie ec, ITfContext* pic) {
    ITfInsertAtSelection* ias = nullptr;
    if (FAILED(pic->QueryInterface(IID_ITfInsertAtSelection, reinterpret_cast<void**>(&ias)))) return false;
    ITfRange* range = nullptr;
    HRESULT hr = ias->InsertTextAtSelection(ec, TF_IAS_QUERYONLY, nullptr, 0, &range);
    ias->Release();
    if (FAILED(hr) || !range) return false;
    ITfContextComposition* cc = nullptr;
    if (SUCCEEDED(pic->QueryInterface(IID_ITfContextComposition, reinterpret_cast<void**>(&cc)))) {
        ITfComposition* comp = nullptr;
        if (SUCCEEDED(cc->StartComposition(ec, range, static_cast<ITfCompositionSink*>(this), &comp)) && comp) {
            composition_ = comp;
            TF_SELECTION sel{};
            sel.range = range;
            sel.style.ase = TF_AE_NONE;
            sel.style.fInterimChar = FALSE;
            pic->SetSelection(ec, 1, &sel);
        }
        cc->Release();
    }
    range->Release();
    return composition_ != nullptr;
}

void TextService::EndComposition(TfEditCookie ec, ITfContext* pic) {
    if (!composition_) return;
    ITfRange* range = nullptr;
    if (SUCCEEDED(composition_->GetRange(&range))) {
        SetAttribute(ec, pic, range, false);
        // 游標移到送出文字的後面
        ITfRange* end = nullptr;
        if (SUCCEEDED(range->Clone(&end))) {
            end->Collapse(ec, TF_ANCHOR_END);
            TF_SELECTION sel{};
            sel.range = end;
            sel.style.ase = TF_AE_NONE;
            sel.style.fInterimChar = FALSE;
            pic->SetSelection(ec, 1, &sel);
            end->Release();
        }
        range->Release();
    }
    composition_->EndComposition(ec);
    composition_->Release();
    composition_ = nullptr;
}

void TextService::SetAttribute(TfEditCookie ec, ITfContext* pic, ITfRange* range, bool on, TfGuidAtom atom) {
    if (atom == TF_INVALID_GUIDATOM) atom = attrAtom_;
    if (atom == TF_INVALID_GUIDATOM) return;
    ITfProperty* prop = nullptr;
    if (FAILED(pic->GetProperty(GUID_PROP_ATTRIBUTE, &prop))) return;
    if (on) {
        VARIANT v;
        v.vt = VT_I4;
        v.lVal = (LONG)atom;
        prop->SetValue(ec, range, &v);
    } else {
        prop->Clear(ec, range);
    }
    prop->Release();
}

bool TextService::CaretRect(TfEditCookie ec, ITfContext* pic, int caret, RECT& rc) {
    bool ok = false;
    ITfContextView* view = nullptr;
    if (SUCCEEDED(pic->GetActiveView(&view))) {
        ITfRange* range = nullptr;
        if (composition_ && SUCCEEDED(composition_->GetRange(&range))) {
            ITfRange* at = nullptr;
            if (SUCCEEDED(range->Clone(&at))) {
                LONG moved = 0;
                at->Collapse(ec, TF_ANCHOR_START);
                at->ShiftStart(ec, caret, &moved, nullptr);
                at->Collapse(ec, TF_ANCHOR_START);
                BOOL clipped = FALSE;
                ok = SUCCEEDED(view->GetTextExt(ec, at, &rc, &clipped)) && (rc.bottom > rc.top || rc.left || rc.top);
                at->Release();
            }
            if (!ok) {
                BOOL clipped = FALSE;
                ok = SUCCEEDED(view->GetTextExt(ec, range, &rc, &clipped)) && (rc.bottom > rc.top || rc.left || rc.top);
            }
            range->Release();
        } else {
            TF_SELECTION sel{};
            ULONG fetched = 0;
            if (SUCCEEDED(pic->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &sel, &fetched)) && fetched == 1) {
                BOOL clipped = FALSE;
                ok = SUCCEEDED(view->GetTextExt(ec, sel.range, &rc, &clipped)) && (rc.bottom > rc.top || rc.left || rc.top);
                sel.range->Release();
            }
        }
        view->Release();
    }
    if (!ok) {
        // 程式不提供文字位置：用系統游標
        GUITHREADINFO gti{sizeof(gti)};
        if (GetGUIThreadInfo(GetCurrentThreadId(), &gti) && gti.hwndCaret) {
            rc = gti.rcCaret;
            MapWindowPoints(gti.hwndCaret, nullptr, reinterpret_cast<POINT*>(&rc), 2);
            ok = true;
        } else {
            POINT pt{};
            GetCursorPos(&pt);
            rc = {pt.x, pt.y, pt.x, pt.y + 20};
            ok = true;
        }
    }
    return ok;
}

void TextService::FinishComposition() {
    if (!composition_) {
        engine_.Reset();
        cand_.Hide();
        return;
    }
    engine_.CommitAll();
    const std::wstring text = engine_.TakeCommit();
    // 收尾可能是非同步的：把舊的 composition 交給 edit session，自己的狀態立刻清乾淨，
    // 這樣新視窗的輸入不會碰到舊視窗的組字
    Microsoft::WRL::ComPtr<ITfComposition> comp;
    comp.Attach(composition_);
    composition_ = nullptr;
    ITfRange* range = nullptr;
    ITfContext* pic = nullptr;
    if (SUCCEEDED(comp->GetRange(&range))) {
        range->GetContext(&pic);
        range->Release();
    }
    if (pic) {
        const TfGuidAtom atom = attrAtom_;
        RunEditSession(static_cast<ITfTextInputProcessorEx*>(this), pic, clientId_,
                       TF_ES_READWRITE | TF_ES_ASYNCDONTCARE,
                       [comp, text, atom, ref = Microsoft::WRL::ComPtr<ITfContext>(pic)](TfEditCookie ec) {
                           ITfRange* r = nullptr;
                           if (SUCCEEDED(comp->GetRange(&r))) {
                               r->SetText(ec, TF_ST_CORRECTION, text.c_str(), (LONG)text.size());
                               ITfProperty* prop = nullptr;
                               if (atom != TF_INVALID_GUIDATOM && SUCCEEDED(ref->GetProperty(GUID_PROP_ATTRIBUTE, &prop))) {
                                   prop->Clear(ec, r);
                                   prop->Release();
                               }
                               r->Release();
                           }
                           comp->EndComposition(ec);
                           return S_OK;
                       });
        pic->Release();
    }
    cand_.Hide();
}

STDMETHODIMP TextService::OnCompositionTerminated(TfEditCookie, ITfComposition* comp) {
    if (composition_ && comp == composition_) {
        composition_->Release();
        composition_ = nullptr;
    }
    engine_.TakeCommit();
    engine_.Reset();
    cand_.Hide();
    return S_OK;
}

STDMETHODIMP TextService::OnSetFocus(ITfDocumentMgr*, ITfDocumentMgr*) {
    try {
        FinishComposition();
    } catch (...) {
    }
    SetLastContext(nullptr);
    return S_OK;
}

STDMETHODIMP TextService::OnKillThreadFocus() {
    cand_.Hide();
    return S_OK;
}

ITfContext* TextService::FocusedContext() const {
    if (!threadMgr_) return nullptr;
    ITfDocumentMgr* dm = nullptr;
    ITfContext* pic = nullptr;
    if (SUCCEEDED(threadMgr_->GetFocus(&dm)) && dm) {
        dm->GetTop(&pic);
        dm->Release();
    }
    return pic;
}

void TextService::SetOpenCloseCompartment(bool open) {
    ITfCompartmentMgr* mgr = nullptr;
    if (!threadMgr_ || FAILED(threadMgr_->QueryInterface(IID_ITfCompartmentMgr, reinterpret_cast<void**>(&mgr)))) return;
    ITfCompartment* comp = nullptr;
    if (SUCCEEDED(mgr->GetCompartment(GUID_COMPARTMENT_KEYBOARD_OPENCLOSE, &comp))) {
        VARIANT v;
        v.vt = VT_I4;
        v.lVal = open ? 1 : 0;
        comp->SetValue(clientId_, &v);
        comp->Release();
    }
    mgr->Release();
}

// ---------------------------------------------------------------- 顯示屬性

STDMETHODIMP TextService::EnumDisplayAttributeInfo(IEnumTfDisplayAttributeInfo** out) {
    if (!out) return E_INVALIDARG;
    *out = new (std::nothrow) rrtsf::EnumDisplayAttributeInfo();
    return *out ? S_OK : E_OUTOFMEMORY;
}

STDMETHODIMP TextService::GetDisplayAttributeInfo(REFGUID guid, ITfDisplayAttributeInfo** out) {
    if (!out) return E_INVALIDARG;
    *out = nullptr;
    int which = IsEqualGUID(guid, GUID_RuoRuoDisplayAttributeInput) ? 0
                : IsEqualGUID(guid, GUID_RuoRuoDisplayAttributeTarget) ? 1 : -1;
    if (which < 0) return E_INVALIDARG;
    *out = new (std::nothrow) DisplayAttributeInfo(which);
    return *out ? S_OK : E_OUTOFMEMORY;
}

// ---------------------------------------------------------------- 設定

STDMETHODIMP TextService::GetDisplayName(BSTR* name) {
    if (!name) return E_INVALIDARG;
    *name = SysAllocString(L"若若輸入法設定");
    return *name ? S_OK : E_OUTOFMEMORY;
}

STDMETHODIMP TextService::Show(HWND parent, LANGID, REFGUID) {
    LaunchSettings(parent);
    return S_OK;
}

void LaunchSettings(HWND parent) {
    // 已經開著就叫到前面（在前景程式裡呼叫，SetForegroundWindow 才會成功）
    if (HWND old = FindWindowW(L"RuoRuoSettings", nullptr)) {
        if (IsIconic(old)) ShowWindow(old, SW_RESTORE);
        SetForegroundWindow(old);
        return;
    }
    // 設定程式跟 DLL 放在一起
    std::wstring exe = ModuleDir() + L"\\RuoRuoSettings.exe";
    if (GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES) {
        // 32 位元 DLL 旁邊沒有設定程式，改用 64 位元那份
        wchar_t pf[MAX_PATH] = {};
        if (GetEnvironmentVariableW(L"ProgramW6432", pf, MAX_PATH))
            exe = std::wstring(pf) + L"\\RuoRuoIME\\RuoRuoSettings.exe";
    }
    ShellExecuteW(parent, L"open", exe.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

}  // namespace rrtsf
