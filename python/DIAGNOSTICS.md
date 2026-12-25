# Python diagnostics

From the MergeSource root:

```sh
python3 tools/scripts/check_python_lsp.py libs/faustus/python \
    --report .cache/python-lsp/faustus.json
```

The check reads the configuration of the Python language servers currently
running in Sublime. It captures their actual executable arguments, initialization
parameters, and per-file settings through Sublime LSP's own configuration resolver.
It then runs separate language-server processes to check the selected code.

There is no copied rule list or pinned server version. Changing the active LSP
settings or updating its server automatically changes the next check. Faustus's
old local Ruff rule selection was removed because it masked the editor defaults.

The Sublime bridge never opens, focuses, edits, or closes tabs. It only reads
session configuration and existing buffer contents. Closed files are read from
disk by the checker. Diagnostics are requested from isolated server processes;
server requests to edit files or show documents are refused.

Both pull and push diagnostics are supported. A missing configuration, missing
server, incomplete response, or timeout produces a check failure, never a clean
result. `--server LSP-ruff` can explicitly limit a troubleshooting run; the default
checks all active Python language servers. Reports contain diagnostics rather
than private configuration or environment values.

The bridge is installed in Sublime's User package as
`mergesource_lsp_diagnostics.py`; its source is
[`tools/sublime/lsp_diagnostics.py`](../../../../tools/sublime/lsp_diagnostics.py).
On another workstation, install that source file in Sublime's User package first.
Sublime must be running with the MergeSource project and Python LSP sessions active.

The root `pyrightconfig.json` selects `libs/faustus/python/.venv` and the binding's
`src` directory. This lets basedpyright resolve NumPy from the same uv environment
that runs the testbed. Diagnostic severities and type-checking mode are unchanged.

The root `AGENTS.md` requires this check after future Python edits by default.
