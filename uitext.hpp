// Text helpers for the UI that need no GPU (ui.hpp; tested in tests/errand_test.cpp).
#pragma once
#include <cctype>
#include <string>
#include <vector>

// A line in capitals in sentence case ("FOLLOWING ANTON" -> "Following Anton"): `proper` (lower case,
// longest first) keeps names' capitals; "I" stays one. Lines with lower case already are left as they
// are, unless `force` (then only the first letter is raised).
static inline std::string uiSentence(std::string t, const std::vector<std::string> &proper = {}, bool force = false) {
  bool lower = false;
  for (char ch : t) lower = lower || std::islower((unsigned char)ch);
  if (lower && !force) return t;
  if (!lower) {
    std::string lo = t;
    for (char &ch : lo) ch = char(std::tolower((unsigned char)ch));
    t = lo;
    auto wordAt = [&](size_t a, size_t n) { return (a == 0 || !std::isalpha((unsigned char)lo[a - 1])) && (a + n >= lo.size() || !std::isalpha((unsigned char)lo[a + n])); };
    for (const std::string &p : proper)
      for (size_t a = lo.find(p); a != std::string::npos; a = lo.find(p, a + 1))
        if (wordAt(a, p.size()))
          for (size_t k = a; k < a + p.size(); ++k) if (k == a || lo[k - 1] == ' ' || lo[k - 1] == '-') t[k] = char(std::toupper((unsigned char)t[k]));
    for (size_t k = 0; k < t.size(); ++k)  // "i", "i'm", "i'd": I
      if (t[k] == 'i' && wordAt(k, 1) && (k + 1 >= t.size() || t[k + 1] == ' ' || t[k + 1] == '\'')) t[k] = 'I';
    for (size_t k = 2; k < t.size(); ++k)  // a new sentence: "... TOO FAST. TRY AGAIN" -> "... too fast. Try again"
      if (t[k - 1] == ' ' && (t[k - 2] == '.' || t[k - 2] == '!' || t[k - 2] == '?')) t[k] = char(std::toupper((unsigned char)t[k]));
  }
  for (char &ch : t) if (std::isalpha((unsigned char)ch)) { ch = char(std::toupper((unsigned char)ch)); break; }
  return t;
}
