# 0057 — api_key_env holds a variable's name, never the key

Status: accepted (extends ADR 0011)

## Context

`[models.<tier>] api_key_env` names the environment variable with the API key (ADR 0011); the key itself is never
stored. The GUI field "Key variable" took any text, so a key pasted there was written to karkas.toml in plain text
(a file that is often committed), did not work (Karkas looked for a variable of that name), and came back in the
"... is not set" messages of the GUI, `karkas ai` and the health check.

## Decision

- `core::is_env_var_name`: A-Z, 0-9 and _, not a digit first, at most 64 characters, and nothing that
  `core::looks_like_secret` flags: key prefixes of the common providers (`sk-`, `sk_`, `gsk_`, `xai-`, `AIza`,
  `ghp_`, `hf_`, `xox`, `nvapi-`, `pplx-`, `r8_`, AWS `AKIA` / `ASIA` ids, ...), a run of 20+ characters with
  digits and lower-case letters, 24+ capitals and digits without `_`.
- Written: `set_config_value` refuses any other `api_key_env`; every writer (GUI, `karkas ai`, presets) goes
  through it. The message never repeats the value.
- Loaded: an invalid value is dropped at once (not kept in memory) and `ModelTier::key_env_error` says why;
  `make_provider` fails with that text instead of falling back to the provider's default variable; the health check
  reports it as `BadKeyVariable` (most serious after "no models"), "API key in karkas.toml" when it looked like a
  key: the GUI status bar, Settings -> AI and `karkas ai` show it with "delete it, revoke it, name the variable".
- GUI form: a value that looks like a key is masked as it is typed, refused with "enter the NAME of the variable"
  (Save and Fetch models disabled) and can be cleared; editing a tier whose value was dropped offers its preset's
  variable, and Save replaces the line in the file.

## Consequences

- A project whose karkas.toml has a key in `api_key_env` still opens; that tier's runs stop with the message until
  the line is fixed, and the key is shown nowhere.
- Lower-case variable names are not accepted (none of the presets, templates or docs use them).
