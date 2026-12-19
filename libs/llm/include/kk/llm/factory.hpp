#pragma once
// The client of a model tier: an API by its provider, or the Hub.
#include <memory>

#include "kk/core/config.hpp"
#include "kk/core/error.hpp"
#include "kk/llm/http.hpp"
#include "kk/llm/types.hpp"

namespace kk::llm {

// Builds the provider for a model tier from the config. The API key comes from the
// environment (ANTHROPIC_API_KEY; OPENAI_API_KEY for openai_compat, optional).
kk::Result<std::unique_ptr<IProvider>> make_provider(const core::ModelTier& tier, const core::Config& cfg,
                                                     IHttpTransport& http);

}  // namespace kk::llm
