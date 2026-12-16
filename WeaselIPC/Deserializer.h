#pragma once
#include <ResponseParser.h>
#include <functional>
#include <sstream>
#include <string>

namespace weasel {

// Kaoke (L4): the text comes from the server. Read it into `t` and report
// whether that worked. No message box: this runs inside every app that uses
// the IME, and a bad reply must not be able to pop up windows there.
template <typename T>
bool TryDeserialize(std::wstring const& text, T& t) {
  try {
    std::wstringstream ss(text);
    boost::archive::text_wiarchive ia(ss);
    ia >> t;
    return true;
  } catch (const std::exception& e) {
    const std::string msg =
        std::string("Kaoke IPC: cannot read a server reply: ") + e.what() +
        "\n";
    ::OutputDebugStringA(msg.c_str());
  } catch (...) {
    ::OutputDebugStringA("Kaoke IPC: cannot read a server reply\n");
  }
  return false;
}
class Deserializer {
 public:
  typedef std::vector<std::wstring> KeyType;
  typedef std::shared_ptr<Deserializer> Ptr;
  typedef std::function<Ptr(ResponseParser* pTarget)> Factory;

  Deserializer(ResponseParser* pTarget) : m_pTarget(pTarget) {}
  virtual ~Deserializer() {}
  virtual void Store(KeyType const& key, std::wstring const& value) {}

  static void Initialize(ResponseParser* pTarget);
  static void Define(std::wstring const& action, Factory factory);
  static bool Require(std::wstring const& action, ResponseParser* pTarget);

 protected:
  ResponseParser* m_pTarget;

 private:
  static std::map<std::wstring, Factory> s_factories;
};

}  // namespace weasel
