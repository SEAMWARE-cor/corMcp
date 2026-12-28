# corMcp - an MCP server for NGSI-LD brokers

corMcp gives an AI model read access to an NGSI-LD context broker (ETSI TS 104 175) - its data and, on coraine,
the broker itself: health, configuration, why a subscription does not notify - through the
[Model Context Protocol](https://modelcontextprotocol.io). The model asks in tools - "the vehicles faster
than 90 km/h near Sol" - and corMcp makes the NGSI-LD requests: `GET /entities?type=Vehicle&q=speed>90&georel=...`.

It works with any NGSI-LD broker over HTTP. The model never runs in corMcp: it runs at its provider, and an
MCP host (Claude Code, for one) passes its tool calls to corMcp.

## Build

corMcp is built on the cor-libs, as coraine is - sibling checkouts (`../corRest`, `../corJson`, ...), each
built there:

```
make                  # ./corMcp
make install          # /usr/local/bin/corMcp (PREFIX=..., DESTDIR=...)
```

`COR_LIBS=<dir>` for cor-libs checked out elsewhere.

## Run

```
corMcp --broker http://localhost:1026 [--tenant T] [--context URL] [--token-env VAR] [--limit-max N] [--docs dir:file.md]
```

| Option | Environment | |
|---|---|---|
| `--broker`, `-b` | `CORMCP_BROKER` | the broker's base URL (required) |
| `--tenant`, `-t` | `CORMCP_TENANT` | the tenant every request goes to (`NGSILD-Tenant`); default: the broker's default tenant |
| `--context`, `-ctx` | `CORMCP_CONTEXT` | the @context URL the short names (`Vehicle`, `speed`) expand with, sent as `Link`; default: the core context |
| `--token-env`, `-te` | `CORMCP_TOKEN_ENV` | the environment variable holding a bearer token, sent as `Authorization` - never a command-line argument |
| `--docs`, `-d` | `CORMCP_DOCS` | Markdown the model may search and read (`search_docs`, `read_doc`): directories (their `.md` files, and one level of subdirectories) and files, `:`-separated - coraine's `doc/`, its `CHANGELOG.md` and `changelog.d/`, a knowledge base. Without it, the two tools are not listed |
| `--rules-tenant`, `-rt` | `CORMCP_RULES_TENANT` | the tenant corCep's Rule entities are in - `list_rules` reads them there; default `cep` |
| `--cep` | `CORMCP_CEP` | corCep's base URL (`http://host:7602`): `dry_run_rule` replays rules on its `POST /dry-run`, with the user's token (corCep `--jwks`, the editor role). Without it, `dry_run_rule` says it cannot |
| `--limit-max`, `-lm` | `CORMCP_LIMIT_MAX` | the largest `limit` a tool call may ask for: 1-1000, default 100 (another value: corMcp does not start); a tool call asking for more gets this many |

An option on the command line wins over its environment variable; an environment variable set to a value
the option does not take stops corMcp all the same. `-u` lists the options, `-U` with their environment
variables and defaults.

The transport is stdio: one JSON-RPC message a line on stdin, the answers on stdout, the log on stderr
(every tool call: the tool, its arguments, ok or error, milliseconds).

A session is bound to one broker, one tenant, one @context and one token. No tool takes a tenant or an
@context: the model cannot reach a tenant the user did not choose.

Claude Code, for example:

```
claude mcp add ngsild -- corMcp --broker http://localhost:1026
```

## Tools

All read-only.

### The data

| Tool | NGSI-LD | Arguments (required in bold) |
|---|---|---|
| `list_types` | `GET /types?details=true` | - |
| `list_attributes` | `GET /attributes?details=true`, or `GET /types/{type}` | type |
| `query_entities` | `GET /entities` | type, ids, idPattern, q, scopeQ, geoQ, csf, pick, omit, datasetId, lang, format, limit, offset |
| `get_entity` | `GET /entities/{id}` | **id**, pick, omit, datasetId, lang, format |
| `count_entities` | `GET /entities?count=true&limit=0` | type, ids, idPattern, q, scopeQ, geoQ, csf |
| `temporal` | `GET /temporal/entities[/{id}]` | **timerel** (`before`, `after`, `between`), **timeAt**, endTimeAt (**required with `between`**), id, type, ids, idPattern, q, scopeQ, geoQ, csf, attrs, timeproperty (default `observedAt`), lastN, aggrMethods, aggrPeriodDuration, pick, omit, datasetId, lang, format, limit, offset |
| `list_subscriptions` | `GET /subscriptions` | limit, offset |
| `query_registrations` | `GET /csourceRegistrations` (NGSI-LD wants at least one filter, § 5.10.2.4) | type, ids, idPattern, attrs, q, csf, limit, offset |

### The broker itself

About the broker, not its data - read from coraine's admin API (`/admin/...`, beside `/ngsi-ld/v1`). The
user's token must be allowed there; another broker answers 404, and the tool says the admin API is not there.

| Tool | Reads | Arguments (required in bold) |
|---|---|---|
| `broker_status` | `/admin/version`, `/admin/health`, `/admin/tenants`, `/admin/plugins`, `/admin/metrics` | - |
| `broker_config` | `/admin/config` - by default only the options not at their default; secrets never shown | match, all |
| `diagnose_subscription` | `GET /subscriptions/{id}?options=sysAttrs`, counts of `GET /entities`, the entity with sysAttrs | **id**, entityId |
| `broker_metrics` | `/admin/metrics`, summed over the labels | match |
| `list_indexes` | `/admin/indexes`, `/admin/troeIndexes` | - |
| `bridge_inventory` | `/admin/bridges/{bridge}/inventory` | **bridge** |
| `read_log` | `/admin/log/lines` (coraine 0.8+: the recent log the broker keeps in memory) | lines, types (`EW`), match, since |
| `security_review` | `/admin/config` - who can do what: auth, HTTPS, CORS, the admin API, the other ports, the databases' credentials | - |
| `diagnose_device` | `GET /bridges`, `/channels`, `/dataChannels`, the entity with sysAttrs, the bridge's lines of `/admin/log/lines` | **entity**, attribute |

`broker_status` ends in `findings`: what needs attention (5xx errors, memory near its budget, the store
paused, failed notifications or forwards), or "nothing found". `diagnose_subscription` answers with
`checks`, each `ok` true, false (a reason it does not notify) or null (to know): status and expiry, the
endpoint (a placeholder domain, `localhost`), the delivery so far, whether any entity matches its entities,
q, scopeQ, geoQ and watched attributes now, its triggers and throttling - and with `entityId`, whether that
entity is selected and matches, and whether its watched attributes changed after the subscription was made.

`security_review` answers with `findings`, each with a severity (`high`, `medium`, `info`, `ok`), why and the
fix, and `notChecked`: what a configuration cannot show (the network around the broker, the identity provider).
`diagnose_device` answers with `checks` as `diagnose_subscription` does: a Bridge not available, no Channel
mapping the entity, a Channel dormant (and why, in the bridge's words), no sample in since the start, payloads
refused, an outbound-only Channel, the attribute still `"uninitialized"` - and the bridge's errors in the log.

### Rules, documentation and models

| Tool | Reads | Arguments (required in bold) |
|---|---|---|
| `search_docs` | the `--docs` Markdown, cut at its headings: the sections that best match the words, with a matching line | **query** |
| `read_doc` | a section with its subsections (in parts when long); a file's headings; the files | file, section, offset |
| `list_rules` | corCep's Rule entities (`GET /entities?type=Rule&options=keyValues` in `--rules-tenant`): when, then, else, enabled, and corCep's statistics - fired, firedAt, lastError | match |
| `dry_run_rule` | corCep's `POST /dry-run` (`--cep`): what rules would do with events made up for them - nothing written | **rules**, **events**, entities, start, for |
| `smart_data_model` | FIWARE's Smart Data Models on GitHub (`raw.githubusercontent.com/smart-data-models`): the official list searched; a model's description, attributes, required ones and normalized NGSI-LD example | search, model, subject |

`list_rules` is the one tool that reads another tenant than the session's: corCep's rules tenant, named by
the user's configuration (`--rules-tenant`), never by the model. `dry_run_rule` and `smart_data_model` reach
beyond the broker: corCep, with the user's token; a public file on GitHub, nothing of the user's in it.

`geoQ` is an object: **georel**, **geometry**, **coordinates**, and geoproperty (default `location`).
A required argument that is missing is a tool error before anything is sent: `'timeAt' is required (a string)`.

What a tool returns:
- **concise** by default - lossless: sub-attributes, `unitCode`, `observedAt`, `datasetId`, Property and
  Relationship all kept. `format: simplified` (the values alone) only when the model asks.
- `temporal` is **normalized** by default (each instance in full); `format: temporalValues` gives
  `[value, time]` pairs, `concise` the concise form. With `aggrMethods` (`totalCount`, `distinctCount`,
  `sum`, `avg`, `min`, `max`, `stddev`, `sumsq`) the request is `options=aggregatedValues` and `format` is
  not used.
- `pick` always keeps `id` and `type`.
- A list: `{ count, returned, more, <items> }`; `limit` 20 by default.
- A string longer than 1000 characters and an array longer than 100 items are cut, with a marker:
  `…[+513 characters cut]`, `…[+51 items cut]`.
- The result is `structuredContent`, and the same JSON, compact, as the text content.
- A broker error is a tool error (`isError`) with the broker's status, title and detail - text the model can
  act on. A bad argument too: `'limit' must be an integer, 1 or more`.

## MCP

The MCP revisions 2025-11-25, 2025-06-18, 2025-03-26 and 2024-11-05: `initialize` answers with the
client's revision when corMcp speaks it, else the newest. Methods: `initialize`, `ping`, `tools/list`,
`tools/call`; notifications are accepted and not answered. No batches (removed from MCP in 2025-06-18).

## Tests

```
make unit-test             # the unit tests: no broker needed (T=<text>: only those with the text in <file>.<test>)
make test-san              # the same under the address and undefined-behaviour sanitizers
make test-valgrind         # under valgrind: an error or a leak fails the test it is in
make coverage              # the lines of each source file, and how many of them the unit tests ran
```

The unit tests are in `test/*Test.c`, on corBase's runner (corBase's README, "Unit tests"): every tool, called with a
JSON-RPC message, against a scripted HTTP server in the test (`test/peer.h`: 127.0.0.1, a port the system gives) - what
the tool asks for, and what it makes of each answer - and `main()` with its options. CI runs them for every pull
request, on x86-64, ARM and macOS.

```
BROKER_URL=http://localhost:1026 make test
```

`make test` is against a real broker: its checks make entities of their own (a type with a per-run suffix), call
every tool, try the protocol errors, and delete the entities. A check the broker cannot pass (a broker with no
temporal API) is reported as skipped, with the broker's answer.

## Evaluation

`eval/` measures how well a model answers with corMcp's tools - what the descriptions teach it ("this tool is
for that"). Three sets of fixed data, each seeded in a tenant of its own, and questions in plain language, each
asked in a fresh conversation:

| Set | Tenant | Data | Questions |
|---|---|---|---|
| `fleet` | `mcpeval` | Madrid: 12 vehicles, 3 depots, 25 parking spots, 3 air-quality stations with a day of NO2 history, a subscription | 38 |
| `building` | `mcpbuilding` | Berlin: 2 office buildings, 16 rooms, 4 HVAC units, 2 energy meters with a day of history | 21 |
| `diagnosis` | `mcpdiag` | 3 temperature sensors and six subscriptions that never notify, each for its own reason; questions on the broker itself (health, indexes, the docs) - scored on the whole answer, not an ANSWER line; needs coraine's admin API | 11 |

No example in corMcp's descriptions comes from any set (they use shops: `Store`, `stock`, the Eiffel
Tower), so what a model gets right, the descriptions taught it.

```
ANTHROPIC_API_KEY=... python3 eval/run.py --broker http://localhost:1026 [--set fleet,building] [--model M] [--cases a,b] [--label L]
```

Each answer is scored: right or wrong (the expected answers are computed from the data; lists and numbers
are read from the answer's last line, `ANSWER: ...`, which the evaluation's system prompt asks for), the tools
a good answer uses, and the tool calls against a budget; tokens and seconds are recorded. A call the host
could not route to corMcp (a tool name the model wrote without the host's prefix) is counted apart. A run writes
`eval/results/<time>-<provider>-<model>[-label].json`; `--rescore <file>` scores a run again with the current
cases, without calling the model. The questions that need the temporal API are skipped on a broker without
one.

## Licence

Apache-2.0
