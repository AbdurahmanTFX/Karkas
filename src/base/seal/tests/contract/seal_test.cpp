// Sums and signatures against the numbers of the standards (docs/adr/0105).
#include <doctest/doctest.h>

#include <string>
#include <string_view>

#include "kk/base/seal.hpp"

using namespace kk;

namespace {

// RFC 8032, 7.1, TEST 1 and TEST 2.
constexpr std::string_view kSecret = "9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60";
constexpr std::string_view kKey = "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a";
constexpr std::string_view kOfNothing =
    "e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e065224901555fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b";
constexpr std::string_view kSecret2 = "4ccd089b28ff96da9db6c346ec114e0f5b8a319f35aba624da8cf6ed4fb8a6fb";
constexpr std::string_view kKey2 = "3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c";
constexpr std::string_view kOfR =
    "92a009a9f0d4cab8720e820b5f642540a2b27b5416503f8fb3762223ebdb69da085ac1e43e15996e458f3613d0f11d8c387b2eaeb4302aeeb00d291612bb0c00";

}  // namespace

TEST_CASE("seal: the sum of a text is the one of the standard, whatever its length") {
  CHECK(base::sha256_hex("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
  CHECK(base::sha256_hex("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  CHECK(base::sha256_hex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") == "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
  CHECK(base::sha256_hex(std::string(1000000, 'a')) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
}

TEST_CASE("seal: keys and signatures are those of the standard") {
  CHECK(base::public_key(kSecret).value_or("") == kKey);
  CHECK(base::sign(kSecret, "").value_or("") == kOfNothing);
  CHECK(base::public_key(kSecret2).value_or("") == kKey2);
  CHECK(base::sign(kSecret2, "r").value_or("") == kOfR);
  CHECK(base::signed_by(kKey, "", kOfNothing));
  CHECK(base::signed_by(kKey2, "r", kOfR));
}

TEST_CASE("seal: a changed text, another key and a changed signature are not signed") {
  const std::string text = "the catalogue of the library";
  const auto signature = base::sign(kSecret, text).value_or("");
  REQUIRE(base::signed_by(kKey, text, signature));
  for (std::size_t i = 0; i < text.size(); ++i) {
    auto other = text;
    other[i] = static_cast<char>(other[i] ^ 1);
    CHECK_FALSE(base::signed_by(kKey, other, signature));
  }
  CHECK_FALSE(base::signed_by(kKey, text + "\n", signature));
  CHECK_FALSE(base::signed_by(kKey2, text, signature));
  auto broken = signature;
  broken[5] = broken[5] == '0' ? '1' : '0';
  CHECK_FALSE(base::signed_by(kKey, text, broken));
}

TEST_CASE("seal: what is no key and no signature is refused, not read as one") {
  const auto signature = base::sign(kSecret, "a").value_or("");
  for (const std::string bad : {"", "00", "not a key", "9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f6", "zz61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60"}) {
    CAPTURE(bad);
    CHECK_FALSE(base::public_key(bad).has_value());
    CHECK_FALSE(base::sign(bad, "a").has_value());
    CHECK_FALSE(base::signed_by(bad, "a", signature));
    CHECK_FALSE(base::signed_by(kKey, "a", bad));
  }
}

TEST_CASE("seal: every new key is another one, and it signs") {
  const auto a = base::new_secret();
  const auto b = base::new_secret();
  CHECK(a != b);
  const auto key = base::public_key(a);
  REQUIRE(key);
  const auto signature = base::sign(a, "hello");
  REQUIRE(signature);
  CHECK(base::signed_by(*key, "hello", *signature));
  CHECK_FALSE(base::signed_by(base::public_key(b).value_or(""), "hello", *signature));
}
