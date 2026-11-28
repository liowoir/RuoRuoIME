#include "NumberFormat.h"

#include <cmath>
#include <cwchar>

namespace rr {

namespace {

struct Parser {
    const std::wstring& s;
    size_t p = 0;
    bool ok = true;

    void Skip() {
        while (p < s.size() && s[p] == L' ') ++p;
    }
    double Expr() {
        double v = Term();
        while (ok) {
            Skip();
            if (p < s.size() && (s[p] == L'+' || s[p] == L'-')) {
                wchar_t op = s[p++];
                double r = Term();
                v = op == L'+' ? v + r : v - r;
            } else {
                break;
            }
        }
        return v;
    }
    double Term() {
        double v = Factor();
        while (ok) {
            Skip();
            if (p < s.size() && (s[p] == L'*' || s[p] == L'/')) {
                wchar_t op = s[p++];
                double r = Factor();
                if (op == L'/' && r == 0) { ok = false; return 0; }
                v = op == L'*' ? v * r : v / r;
            } else {
                break;
            }
        }
        return v;
    }
    double Factor() {
        Skip();
        if (p >= s.size()) { ok = false; return 0; }
        if (s[p] == L'-') { ++p; return -Factor(); }
        if (s[p] == L'+') { ++p; return Factor(); }
        if (s[p] == L'(') {
            ++p;
            double v = Expr();
            Skip();
            if (p < s.size() && s[p] == L')') ++p; else ok = false;
            return v;
        }
        size_t start = p;
        while (p < s.size() && (iswdigit(s[p]) || s[p] == L'.')) ++p;
        if (start == p) { ok = false; return 0; }
        return _wtof(s.substr(start, p - start).c_str());
    }
};

const wchar_t* kLowerDigits = L"〇一二三四五六七八九";
const wchar_t* kUpperDigits = L"零壹貳參肆伍陸柒捌玖";

// 0–9999 的一節
std::wstring Section(long long n, bool upper) {
    const wchar_t* d = upper ? kUpperDigits : kLowerDigits;
    const wchar_t* units[] = {L"", upper ? L"拾" : L"十", upper ? L"佰" : L"百", upper ? L"仟" : L"千"};
    std::wstring out;
    bool zero = false;
    for (int i = 3; i >= 0; --i) {
        long long p = 1;
        for (int k = 0; k < i; ++k) p *= 10;
        int digit = int(n / p % 10);
        if (digit == 0) {
            if (!out.empty()) zero = true;
            continue;
        }
        if (zero) {
            out += L'零';
            zero = false;
        }
        out += d[digit];
        out += units[i];
    }
    return out;
}

std::wstring ChineseInteger(long long n, bool upper) {
    if (n == 0) return L"零";
    std::wstring sign = n < 0 ? L"負" : L"";
    if (n < 0) n = -n;
    const wchar_t* big[] = {L"", L"萬", L"億", L"兆"};
    std::wstring out;
    bool needZero = false;
    for (int i = 3; i >= 0; --i) {
        long long p = 1;
        for (int k = 0; k < i; ++k) p *= 10000;
        long long sec = n / p % 10000;
        if (sec == 0) {
            if (!out.empty()) needZero = true;
            continue;
        }
        if (!out.empty() && (needZero || sec < 1000)) out += L'零';
        needZero = false;
        out += Section(sec, upper) + big[i];
    }
    // 小寫的「一十二」習慣寫成「十二」
    if (!upper && out.size() >= 2 && out[0] == L'一' && out[1] == L'十') out.erase(0, 1);
    return sign + out;
}

std::wstring Plain(double v) {
    wchar_t buf[64];
    if (std::fabs(v - std::llround(v)) < 1e-9 && std::fabs(v) < 1e15) {
        swprintf(buf, 64, L"%lld", (long long)std::llround(v));
    } else {
        swprintf(buf, 64, L"%.10g", v);
    }
    return buf;
}

std::wstring FullWidthText(const std::wstring& s) {
    std::wstring out;
    for (wchar_t c : s) out += (c >= 0x21 && c <= 0x7E) ? wchar_t(c + 0xFEE0) : c;
    return out;
}

std::wstring Grouped(const std::wstring& plain) {
    size_t dot = plain.find(L'.');
    std::wstring ip = plain.substr(0, dot), fp = dot == std::wstring::npos ? L"" : plain.substr(dot);
    std::wstring sign;
    if (!ip.empty() && ip[0] == L'-') { sign = L"-"; ip.erase(0, 1); }
    std::wstring out;
    for (size_t i = 0; i < ip.size(); ++i) {
        if (i && (ip.size() - i) % 3 == 0) out += L',';
        out += ip[i];
    }
    return sign + out + fp;
}

std::wstring ChineseNumber(const std::wstring& plain, bool upper) {
    size_t dot = plain.find(L'.');
    long long ip = _wtoi64(plain.substr(0, dot).c_str());
    std::wstring out = ChineseInteger(ip, upper);
    if (ip == 0 && !plain.empty() && plain[0] == L'-') out = L"負" + out;
    if (dot != std::wstring::npos) {
        out += L"點";
        for (size_t i = dot + 1; i < plain.size(); ++i)
            if (iswdigit(plain[i])) out += (upper ? kUpperDigits : kLowerDigits)[plain[i] - L'0'];
    }
    return out;
}

std::wstring DigitByDigit(const std::wstring& plain) {
    std::wstring out;
    for (wchar_t c : plain) {
        if (iswdigit(c)) out += kLowerDigits[c - L'0'];
        else if (c == L'.') out += L'點';
        else if (c == L'-') out += L'負';
    }
    return out;
}

}  // namespace

bool EvaluateExpression(const std::wstring& expr, double& result) {
    if (expr.empty()) return false;
    Parser p{expr};
    double v = p.Expr();
    p.Skip();
    if (!p.ok || p.p != expr.size() || std::isnan(v) || std::isinf(v)) return false;
    result = v;
    return true;
}

std::vector<std::wstring> NumberCandidates(const std::wstring& expr) {
    std::vector<std::wstring> out;
    double v = 0;
    if (!EvaluateExpression(expr, v)) {
        if (!expr.empty()) out.push_back(expr);
        return out;
    }
    std::wstring plain = Plain(v);
    bool isExpr = expr.find_first_of(L"+-*/()") != std::wstring::npos && expr != plain;
    if (isExpr) out.push_back(expr + L"=" + plain);
    out.push_back(plain);
    out.push_back(FullWidthText(plain));
    if (std::fabs(v) >= 1000) out.push_back(Grouped(plain));
    out.push_back(ChineseNumber(plain, false));
    out.push_back(ChineseNumber(plain, true));
    out.push_back(DigitByDigit(plain));
    if (v > 0 && std::fabs(v - std::llround(v)) < 1e-9)
        out.push_back(L"新臺幣" + ChineseInteger(std::llround(v), true) + L"元整");
    return out;
}

}  // namespace rr
