#pragma once
// 數字快打：算式求值與各種數字寫法。
#include <string>
#include <vector>

namespace rr {

// 支援 + - * / ( ) 與小數；失敗回傳 false
bool EvaluateExpression(const std::wstring& expr, double& result);
// 依算式產生候選：算式=結果、半形、全形、千分位、中文小寫、大寫、逐字、金額
std::vector<std::wstring> NumberCandidates(const std::wstring& expr);

}  // namespace rr
