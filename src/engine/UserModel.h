#pragma once
// 使用者資料，全部放在 %APPDATA%\RuoRuoIME（UTF-8 文字檔，可以直接編輯）：
//   learned.txt         選字學習紀錄（append-only）
//                         讀音\t詞                     全域學習
//                         @\t讀音\t前文\t後文\t詞      上下文學習
//                         -\t讀音\t詞 / -@\t讀音\t詞   忘記
//   user_phrases.txt    自訂詞：每行「詞 注音 注音 …」
//   history.txt         打過的句子：讀音\t句子（記憶快打）
//   longphrases.txt     長句聯想：句子\t次數
//   templates.txt       文字範本：代碼\t標題\t內容（內容裡的 \n 代表換行）
//   symbols.txt         自訂符號表：分類\t符號\t符號…（沒有就用內建）
//   recent_symbols.txt  最近用過的符號
//   personal_lm.txt     個人用詞頻率：讀音	詞	次數（同一個詞可以有多行，載入時加總）
#include <windows.h>

#include <string>
#include <unordered_map>
#include <vector>

#include "UserFiles.h"

namespace rr {

class UserModel {
public:
    void Init(const std::wstring& dir);
    // 其他行程改了檔案就重新載入；回傳 true 表示內容有變
    bool ReloadIfChanged();
    // 不管有沒有變都重新載入（修復快捷鍵用）
    void Reload() { Load(); }
    const std::wstring& Dir() const { return dir_; }

    // ---- 學習與自訂詞
    void Learn(const std::wstring& key, const std::wstring& phrase);
    void Forget(const std::wstring& key, const std::wstring& phrase);

    struct Entry { std::wstring text; long long seq; bool custom; };
    // 最近學到的排前面
    const std::vector<Entry>* Get(const std::wstring& key) const;

    // 上下文學習：在「前一個詞的讀音 + 這個讀音 + 後一個詞的讀音」下，使用者改成 text。
    struct Context { std::wstring prev, next, text; long long seq; };
    void LearnContext(const std::wstring& key, const std::wstring& prev, const std::wstring& next,
                      const std::wstring& text);
    const std::vector<Context>* GetContexts(const std::wstring& key) const;

    bool IsCustom(const std::wstring& key, const std::wstring& text) const;
    bool HasAny(const std::wstring& key, const std::wstring& text) const;
    bool AddCustom(const std::wstring& key, const std::wstring& text);
    // 刪掉這個詞的自訂詞、全域學習與所有上下文學習
    void ForgetAll(const std::wstring& key, const std::wstring& text);

    // ---- 個人用詞頻率
    struct WordCount { std::wstring text; long long count; };
    const std::vector<WordCount>* Counts(const std::wstring& key) const;
    long long CountTotal() const { return countTotal_; }
    void AddCounts(const std::vector<std::pair<std::wstring, std::wstring>>& words);

    // ---- 打過的句子
    struct Sentence { std::wstring key, text; };
    void AddHistory(const std::wstring& key, const std::wstring& text);
    const std::vector<Sentence>& History() const { return history_; }  // 新的在前

    struct LongPhrase { std::wstring text; int freq; };
    void AddLongPhrase(const std::wstring& text);
    const std::vector<LongPhrase>& LongPhrases() const { return longPhrases_; }

    // ---- 文字範本、符號
    using Template = TemplateItem;
    const std::vector<Template>& Templates() const { return templates_; }

    using SymbolCategory = rr::SymbolCategory;
    const std::vector<SymbolCategory>& Symbols() const { return symbols_; }
    const std::vector<std::wstring>& RecentSymbols() const { return recentSymbols_; }
    void UseSymbol(const std::wstring& s);

private:
    void Load();
    void LoadExtras();
    void Compact();
    void Apply(const std::wstring& key, const std::wstring& phrase, bool forget, bool custom);
    void ApplyContext(const std::wstring& key, const std::wstring& prev, const std::wstring& next,
                      const std::wstring& text);
    bool Append(const std::wstring& line);

    std::wstring dir_, learnedPath_, customPath_, historyPath_, longPath_, templatePath_, symbolPath_, recentPath_, lmPath_;
    FILETIME learnedTime_{}, customTime_{}, templateTime_{}, symbolTime_{}, historyTime_{}, longTime_{}, lmTime_{};
    std::unordered_map<std::wstring, std::vector<Entry>> map_;
    std::unordered_map<std::wstring, std::vector<Context>> ctx_;
    long long seq_ = 0;
    size_t learnedLines_ = 0;

    std::unordered_map<std::wstring, std::vector<WordCount>> counts_;
    long long countTotal_ = 0;
    size_t countLines_ = 0;
    std::vector<Sentence> history_;
    size_t historyLines_ = 0;
    std::vector<LongPhrase> longPhrases_;
    std::vector<Template> templates_;
    std::vector<SymbolCategory> symbols_;
    std::vector<std::wstring> recentSymbols_;
};

}  // namespace rr
