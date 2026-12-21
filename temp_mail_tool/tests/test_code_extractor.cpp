#include "code_extractor.h"
#include <iostream>
#include <cassert>

using namespace TempMail;

static void Check(bool cond, const char* name) {
    if (!cond) {
        std::cerr << "FAIL: " << name << "\n";
        std::exit(1);
    }
    std::cout << "PASS: " << name << "\n";
}

int main() {
    // explicit pattern
    {
        auto codes = ExtractCodes("Your verification code is 123456. Do not share.");
        Check(!codes.empty() && codes[0] == "123456", "explicit code is");
    }
    // colon pattern
    {
        auto codes = ExtractCodes("OTP: 87654321");
        Check(!codes.empty() && codes[0] == "87654321", "OTP colon");
    }
    // standalone 4-digit
    {
        auto codes = ExtractCodes("Your code 4321 expires in 10 minutes");
        bool found = false;
        for (auto& c : codes) if (c == "4321") found = true;
        Check(found, "standalone 4-digit");
    }
    // html stripping
    {
        std::string html = "<p>Your code is <b>998877</b></p>";
        std::string plain = StripHtml(html);
        auto codes = ExtractCodes(plain);
        Check(!codes.empty() && codes[0] == "998877", "html code");
    }
    // entities
    {
        std::string s = DecodeHtmlEntities("Tom &amp; Jerry &#39;hi&#39;");
        Check(s == "Tom & Jerry 'hi'", "entities");
    }
    // no code
    {
        auto codes = ExtractCodes("Hello, no numbers here.");
        Check(codes.empty(), "no code");
    }
    std::cout << "All tests passed\n";
    return 0;
}
