#pragma once
// The client of a model tier: an API by its provider, or the Hub.
#include <memory>

#include "kk/base/error.hpp"
#include "kk/models/http.hpp"
#include "kk/models/types.hpp"
#include "kk/project/config.hpp"

namespace kk::models {

// Builds the provider for a model tier from the config. The API key comes from the
// environment (ANTHROPIC_API_KEY; OPENAI_API_KEY for openai_compat, optional).
Result<std::unique_ptr<IProvider>> make_provider(const project::ModelTier& tier, const project::Config& cfg,
                                                     IHttpTransport& http);

}  // namespace kk::models
