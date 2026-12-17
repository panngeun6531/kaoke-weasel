#pragma once
#include <ResponseParser.h>
#include <cstddef>
#include <functional>
#include <sstream>
#include <string>
#include <boost/archive/text_wiarchive.hpp>
#include <boost/archive/archive_exception.hpp>
#include <boost/serialization/collection_size_type.hpp>
#include <boost/serialization/throw_exception.hpp>
// The member definitions of text_wiarchive_impl and basic_text_iarchive, for
// the archive type below (boost's static library has them only for
// text_wiarchive itself). This is boost's documented way to derive an
// archive ("Derivation from an Existing Archive").
#include <boost/archive/impl/archive_serializer_map.ipp>
#include <boost/archive/impl/basic_text_iarchive.ipp>
#include <boost/archive/impl/text_wiarchive_impl.ipp>

namespace weasel {

// Kaoke (m7): a reply holds at most this many characters (the reply buffer
// is 64 KB), and any one list in it at most this many items.
constexpr size_t kMaxReplyChars = 32 * 1024;
constexpr size_t kMaxReplyItems = 100;

// Kaoke (m7): boost's text_wiarchive with limits, for replies from the
// server. The plain archive takes counts and string lengths from the text:
// a std::vector load reserves and resizes to the count it reads, and a
// std::wstring load resizes to the length it reads, before any element or
// character is read. So a reply of a few bytes ("4000000000 ...") could
// make the app that hosts the IME allocate gigabytes. Here a list longer
// than `max_items`, or a string longer than the text itself (it could
// never be filled), throws archive_exception before anything is allocated.
class BoundedWiarchive
    : public boost::archive::text_wiarchive_impl<BoundedWiarchive> {
 public:
  BoundedWiarchive(std::wistream& is, size_t max_items, size_t max_chars)
      : boost::archive::text_wiarchive_impl<BoundedWiarchive>(is, 0),
        max_items_(max_items),
        max_chars_(max_chars) {
    init();  // reads and checks the archive header, as text_wiarchive does
  }
  ~BoundedWiarchive() override {}

  // Called by boost (load_access) for every primitive; ours are the two
  // below, all others are text_wiarchive's.
  using boost::archive::text_wiarchive_impl<BoundedWiarchive>::load;

  void load(boost::serialization::collection_size_type& t) {
    std::size_t n = 0;
    load(n);
    if (n > max_items_)
      boost::serialization::throw_exception(boost::archive::archive_exception(
          boost::archive::archive_exception::other_exception));
    t = boost::serialization::collection_size_type(n);
  }

  // As text_wiarchive_impl::load(std::wstring&) in boost 1.84, with the
  // length checked before the string is resized.
  void load(std::wstring& ws) {
    std::size_t size = 0;
    *this >> size;
    if (size > max_chars_)
      boost::serialization::throw_exception(boost::archive::archive_exception(
          boost::archive::archive_exception::other_exception));
    is.get();  // the space after the length
    ws.resize(size);
    if (size > 0)
      is.read(&ws[0], static_cast<std::streamsize>(size));
  }

 private:
  const size_t max_items_;
  const size_t max_chars_;
};

// Kaoke (L4, m7): the text comes from the server. Read it into `t` and
// report whether that worked. No message box: this runs inside every app
// that uses the IME, and a bad reply must not be able to pop up windows
// there. Over-long replies, lists of more than `max_items` items and
// strings longer than the reply are refused (false) before anything big is
// allocated.
template <typename T>
bool TryDeserialize(std::wstring const& text,
                    T& t,
                    size_t max_items = kMaxReplyItems) {
  if (text.size() > kMaxReplyChars) {
    ::OutputDebugStringA("Kaoke IPC: server reply too long; ignored\n");
    return false;
  }
  try {
    std::wstringstream ss(text);
    BoundedWiarchive ia(ss, max_items, text.size());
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
