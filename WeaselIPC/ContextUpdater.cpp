#include "stdafx.h"
#include <StringAlgorithm.hpp>
#include <WeaselUtility.h>

#include "Deserializer.h"
#include "ContextUpdater.h"

using namespace weasel;

// Kaoke (L4): more candidates than any page shows; a reply with more is cut.
static constexpr size_t kMaxCandidates = 100;

// ContextUpdater

Deserializer::Ptr ContextUpdater::Create(ResponseParser* pTarget) {
  return Deserializer::Ptr(new ContextUpdater(pTarget));
}

ContextUpdater::ContextUpdater(ResponseParser* pTarget)
    : Deserializer(pTarget) {}

ContextUpdater::~ContextUpdater() {}

void ContextUpdater::Store(Deserializer::KeyType const& k,
                           std::wstring const& value) {
  if (!m_pTarget->p_context || k.size() < 2)
    return;

  if (k[1] == L"preedit") {
    _StoreText(m_pTarget->p_context->preedit, k, value);
    return;
  }

  if (k[1] == L"aux") {
    _StoreText(m_pTarget->p_context->aux, k, value);
    return;
  }

  if (k[1] == L"cand") {
    _StoreCand(k, value);
    return;
  }
}

void ContextUpdater::_StoreText(Text& target,
                                Deserializer::KeyType k,
                                std::wstring const& value) {
  if (k.size() == 2) {
    target.clear();
    target.str = unescape_string(value);
    return;
  }
  if (k.size() == 3) {
    // ctx.preedit.cursor
    if (k[2] == L"cursor") {
      // "start,end,cursor": three fields (L4: upstream checked for two and
      // then read vec[2], past the end of the vector).
      std::vector<std::wstring> vec;
      split(vec, value, L",");
      if (vec.size() < 3)
        return;

      weasel::TextAttribute attr;
      attr.type = HIGHLIGHTED;
      attr.range.start = _wtoi(vec[0].c_str());
      attr.range.end = _wtoi(vec[1].c_str());
      attr.range.cursor = _wtoi(vec[2].c_str());

      target.attributes.push_back(attr);
      return;
    }
  }
}

void ContextUpdater::_StoreCand(Deserializer::KeyType k,
                                std::wstring const& value) {
  CandidateInfo& cinfo = m_pTarget->p_context->cinfo;
  // Kaoke (L4): the candidate list comes from the server. Read it into a
  // copy, then make it consistent before anything indexes it: the panel
  // reads comments[i] and labels[i] for every candidate and uses
  // `highlighted` as an index.
  // Kaoke (m7): the archive itself refuses a reply whose lists (candidates,
  // comments, labels, text attributes) have more than kMaxCandidates items
  // or whose strings are longer than the reply, before it allocates them
  // (BoundedWiarchive in Deserializer.h); the resize below only trims.
  CandidateInfo loaded;
  if (!TryDeserialize(value, loaded, kMaxCandidates)) {
    cinfo.clear();
    cinfo.comments.clear();
    return;
  }
  if (loaded.candies.size() > kMaxCandidates)
    loaded.candies.resize(kMaxCandidates);
  loaded.comments.resize(loaded.candies.size());
  loaded.labels.resize(loaded.candies.size());
  if (loaded.candies.empty() || loaded.highlighted < 0 ||
      static_cast<size_t>(loaded.highlighted) >= loaded.candies.size())
    loaded.highlighted = 0;
  if (loaded.currentPage < 0)
    loaded.currentPage = 0;
  cinfo = std::move(loaded);

  for (auto& cand : cinfo.candies)
    cand.str = unescape_string(cand.str);
  for (auto& lalel : cinfo.labels)
    lalel.str = unescape_string(lalel.str);
  for (auto& comment : cinfo.comments)
    comment.str = unescape_string(comment.str);
}

// StatusUpdater

Deserializer::Ptr StatusUpdater::Create(ResponseParser* pTarget) {
  return Deserializer::Ptr(new StatusUpdater(pTarget));
}

StatusUpdater::StatusUpdater(ResponseParser* pTarget) : Deserializer(pTarget) {}

StatusUpdater::~StatusUpdater() {}

void StatusUpdater::Store(Deserializer::KeyType const& k,
                          std::wstring const& value) {
  if (!m_pTarget->p_status || k.size() < 2)
    return;

  bool bool_value = (!value.empty() && value != L"0");

  if (k[1] == L"schema_id") {
    m_pTarget->p_status->schema_id = value;
    return;
  }

  if (k[1] == L"ascii_mode") {
    m_pTarget->p_status->ascii_mode = bool_value;
    return;
  }

  if (k[1] == L"composing") {
    m_pTarget->p_status->composing = bool_value;
    return;
  }

  if (k[1] == L"disabled") {
    m_pTarget->p_status->disabled = bool_value;
    return;
  }

  if (k[1] == L"full_shape") {
    m_pTarget->p_status->full_shape = bool_value;
    return;
  }
}
