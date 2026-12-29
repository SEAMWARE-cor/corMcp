//
// FILE            brokerTools.c
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// The broker tools - about the broker itself, not its data: is it all right, how is it configured, why does a
// subscription not notify, what do its counters say. All read-only. The admin API they read (/admin/...) is
// coraine's; another broker answers 404 there, and the tools say so.
//
#include <regex.h>                               // regcomp, regexec
#include <stdarg.h>                              // va_list
#include <stdio.h>                               // snprintf
#include <stdlib.h>                              // strtod, atoll
#include <string.h>                              // strcmp, strncmp, strstr, strlen
#include <strings.h>                             // strcasestr
#include <time.h>                                // time, gmtime_r, strftime

#include "corAlloc/corAlloc.h"                   // corAlloc
#include "corAlloc/corAllocStrdup.h"             // corAllocStrdup
#include "corTree/corTreeBuilder.h"              // corTreeObject, corTreeString, ...
#include "corTree/corTreeLookup.h"               // corTreeLookup

#include "corMcp.h"



// -----------------------------------------------------------------------------
//
// get - a GET to the broker; the response in *respP, true: a 2xx
//
static bool get(CorAlloc* allocP, const char* path, const char* query, McpResponse* respP)
{
  mcpBackend->request(allocP, CorVerbGet, path, query, NULL, respP);
  return (respP->status >= 200) && (respP->status <= 299);
}



// -----------------------------------------------------------------------------
//
// adminWhy - why an admin call did not answer, in words the model can pass on
//
static const char* adminWhy(McpResponse* respP)
{
  if (respP->status == 0)   return "the broker did not answer";
  if (respP->status == 401) return "401 - the user's token is not accepted for the admin API";
  if (respP->status == 403) return "403 - the user's access does not include the admin API";
  if (respP->status == 404) return "404 - no such admin resource (not a coraine broker, or a plugin not loaded)";
  if (respP->status > 299)  return "an error from the broker";
  return ((respP->text == NULL) || (respP->text[0] == 0)) ? "the broker's answer is empty" : (respP->body == NULL) ? "the broker's answer is not JSON" : "the broker's answer is not a JSON object";
}



// -----------------------------------------------------------------------------
//
// encoded - a path segment, percent-encoded (':' kept: an entity id is a URI)
//
static char* encoded(CorAlloc* allocP, const char* prefix, const char* segment)
{
  McpStr s;
  strInit(&s, allocP, 256);
  strAdd(&s, prefix);
  strAddUrlEncoded(&s, segment, ":");
  return s.buf;
}



static const char* str(CorNode* objectP, const char* name)
{
  CorNode* nP = (objectP != NULL) ? corTreeLookup(objectP, name) : NULL;
  return ((nP != NULL) && (nP->type == CorString)) ? nP->value.s : NULL;
}

static double num(CorNode* objectP, const char* name, double dflt)
{
  CorNode* nP = (objectP != NULL) ? corTreeLookup(objectP, name) : NULL;
  if (nP == NULL)            return dflt;
  if (nP->type == CorInt)    return (double) nP->value.i;
  if (nP->type == CorFloat)  return nP->value.f;
  return dflt;
}



// -----------------------------------------------------------------------------
//
// Metrics - the Prometheus text of /admin/metrics, summed per name (labels added up)
//
#define METRICS_MAX 256

typedef struct Metric
{
  char    name[96];
  double  value;
} Metric;

typedef struct Metrics
{
  Metric  m[METRICS_MAX];
  int     n;
} Metrics;

static void metricsParse(const char* text, Metrics* mP)
{
  mP->n = 0;

  for (const char* line = text; (line != NULL) && (*line != 0); line = strchr(line, '\n'), line = (line != NULL) ? line + 1 : NULL)
  {
    if ((*line == '#') || (*line == '\n'))
      continue;

    char name[96];
    int  len = 0;
    while ((line[len] != 0) && (line[len] != ' ') && (line[len] != '{') && (line[len] != '\n') && (len < (int) sizeof(name) - 1))
    {
      name[len] = line[len];
      ++len;
    }
    name[len] = 0;

    const char* v = line + len;
    v += strcspn(v, " {\n");                     // the rest of a name longer than the table keeps
    if (*v == '{')
    {
      bool quoted = false;                       // a label's value may have a brace in it, and a \"
      for (++v; (*v != 0) && (*v != '\n') && ((quoted == true) || (*v != '}')); v++)
      {
        if ((*v == '\\') && (v[1] != 0))
          ++v;
        else if (*v == '"')
          quoted = !quoted;
      }
      if (*v != '}')
        continue;
      ++v;
    }
    while (*v == ' ')
      ++v;

    double value = (*v == '\n') ? 0 : strtod(v, NULL);
    int    ix;
    for (ix = 0; ix < mP->n; ix++)
    {
      if (strcmp(mP->m[ix].name, name) == 0)
        break;
    }
    if (ix == mP->n)
    {
      if (mP->n == METRICS_MAX)
        continue;
      snprintf(mP->m[mP->n].name, sizeof(mP->m[0].name), "%s", name);
      mP->m[mP->n].value = 0;
      ++mP->n;
    }
    mP->m[ix].value += value;
  }
}

static double metric(Metrics* mP, const char* name)
{
  for (int ix = 0; ix < mP->n; ix++)
  {
    if (strcmp(mP->m[ix].name, name) == 0)
      return mP->m[ix].value;
  }
  return -1;
}



// -----------------------------------------------------------------------------
//
// whole - a counter as an integer: what an integer cannot hold (+Inf) is the largest there is, NaN is 0
//
static long long whole(double d)
{
  return (d != d) ? 0 : (d >= 9.2e18) ? 9223372036854775807LL : (d <= -9.2e18) ? -9223372036854775807LL : (long long) d;
}



// -----------------------------------------------------------------------------
//
// Findings - the list of what is worth the user's attention
//
static void finding(CorAlloc* allocP, CorNode* listP, const char* severity, const char* text)
{
  CorNode* fP = corTreeObject(allocP, NULL);
  corTreeChildAdd(fP, corTreeString(allocP, "severity", severity));
  corTreeChildAdd(fP, corTreeString(allocP, "text", corAllocStrdup(allocP, text)));
  corTreeChildAdd(listP, fP);
}



// -----------------------------------------------------------------------------
//
// brokerStatus - is the broker all right: version, health, tenants, plugins, the counters that matter
//
CorNode* brokerStatus(CorAlloc* allocP, CorNode* argsP)
{
  (void) argsP;

  McpResponse resp;
  CorNode*    outP      = corTreeObject(allocP, NULL);
  CorNode*    problemsP = corTreeArray(allocP, "findings");
  char        text[512];

  corTreeChildAdd(outP, corTreeString(allocP, "broker", mcpSession.broker));

  if (get(allocP, "/admin/version", NULL, &resp) && (resp.body != NULL))
  {
    const char* v = str(resp.body, "coraine version");
    corTreeChildAdd(outP, corTreeString(allocP, "version", (v != NULL) ? v : "unknown"));
  }
  else if (resp.status == 0)
    return shapeError(allocP, "the broker at %s did not answer: %s", mcpSession.broker, resp.error);
  else
  {
    utf8Printf(text, "the admin API is not available: %s - only the NGSI-LD API can be read", adminWhy(&resp));
    finding(allocP, problemsP, "warning", text);
    corTreeChildAdd(outP, problemsP);
    return shapeResult(allocP, outP, false);
  }

  if (get(allocP, "/admin/health", NULL, &resp) && (resp.body != NULL))
  {
    const char* h = str(resp.body, "status");
    corTreeChildAdd(outP, corTreeString(allocP, "health", (h != NULL) ? h : "unknown"));
    if ((h != NULL) && (strcmp(h, "ok") != 0))
    {
      utf8Printf(text, "health is '%s', not ok", h);
      finding(allocP, problemsP, "problem", text);
    }
  }

  if (get(allocP, "/admin/tenants", NULL, &resp) && (resp.body != NULL))
  {
    resp.body->name = (char*) "tenants";
    corTreeChildAdd(outP, resp.body);
  }

  if (get(allocP, "/admin/plugins", NULL, &resp) && (resp.body != NULL))
  {
    resp.body->name = (char*) "plugins";
    corTreeChildAdd(outP, resp.body);
  }

  //
  // The counters - since the broker started
  //
  static Metrics m;                              // big: not on the stack; one call at a time
  if (get(allocP, "/admin/metrics", NULL, &resp) && (resp.text != NULL))
  {
    metricsParse(resp.text, &m);

    CorNode* memP    = corTreeObject(allocP, "memory");
    double   used    = metric(&m, "ngsild_memory_used_bytes");
    double   budget  = metric(&m, "ngsild_memory_budget_bytes");
    double   res     = metric(&m, "ngsild_memory_resident_bytes");

    if (used >= 0)   corTreeChildAdd(memP, corTreeInteger(allocP, "usedBytes", whole(used)));
    if (budget > 0)  corTreeChildAdd(memP, corTreeInteger(allocP, "budgetBytes", whole(budget)));
    if (res >= 0)    corTreeChildAdd(memP, corTreeInteger(allocP, "residentBytes", whole(res)));
    if ((used >= 0) && (budget > 0))
    {
      long long pct = whole(100 * used / budget + 0.5);
      corTreeChildAdd(memP, corTreeInteger(allocP, "usedPercent", pct));
      if (pct >= 85)
      {
        utf8Printf(text, "memory is at %lld %% of its budget - requests are refused when it is full", pct);
        finding(allocP, problemsP, (pct >= 95) ? "problem" : "warning", text);
      }
    }
    corTreeChildAdd(outP, memP);

    CorNode* reqP     = corTreeObject(allocP, "requests");
    double   worker   = metric(&m, "ngsild_requests_worker_total");
    double   inl      = metric(&m, "ngsild_requests_inline_total");
    double   e4       = metric(&m, "ngsild_errors_4xx_total");
    double   e5       = metric(&m, "ngsild_errors_5xx_total");
    double   refMem   = metric(&m, "ngsild_requests_refused_memory_total");
    double   refPause = metric(&m, "ngsild_requests_refused_store_paused_total");
    double   latSum   = metric(&m, "ngsild_request_latency_seconds_sum");
    double   latCount = metric(&m, "ngsild_request_latency_seconds_count");

    corTreeChildAdd(reqP, corTreeInteger(allocP, "total", whole((worker > 0 ? worker : 0) + (inl > 0 ? inl : 0))));
    if (e4 >= 0)        corTreeChildAdd(reqP, corTreeInteger(allocP, "errors4xx", whole(e4)));
    if (e5 >= 0)        corTreeChildAdd(reqP, corTreeInteger(allocP, "errors5xx", whole(e5)));
    if (refMem >= 0)    corTreeChildAdd(reqP, corTreeInteger(allocP, "refusedMemory", whole(refMem)));
    if (refPause >= 0)  corTreeChildAdd(reqP, corTreeInteger(allocP, "refusedStorePaused", whole(refPause)));
    if ((latCount > 0) && (latSum >= 0))   corTreeChildAdd(reqP, corTreeFloat(allocP, "latencyAvgMs", 1000 * latSum / latCount));
    corTreeChildAdd(outP, reqP);

    if (e5 > 0)
    {
      utf8Printf(text, "%.0f requests failed with a 5xx (a broker-side error) since it started", e5);
      finding(allocP, problemsP, "problem", text);
    }
    if (refMem > 0)
    {
      utf8Printf(text, "%.0f requests were refused for lack of memory", refMem);
      finding(allocP, problemsP, "problem", text);
    }
    if (metric(&m, "ngsild_store_paused") > 0)
      finding(allocP, problemsP, "problem", "the store is paused - writes are refused until it is resumed");

    CorNode* notP   = corTreeObject(allocP, "notifications");
    double   sent   = metric(&m, "ngsild_notifications_sent_total");
    double   failed = metric(&m, "ngsild_notifications_failed_total");
    if (sent >= 0)    corTreeChildAdd(notP, corTreeInteger(allocP, "sent", whole(sent)));
    if (failed >= 0)  corTreeChildAdd(notP, corTreeInteger(allocP, "failed", whole(failed)));
    corTreeChildAdd(outP, notP);
    if (failed > 0)
    {
      utf8Printf(text, "%.0f of %.0f notifications failed - diagnose_subscription says which subscription", failed, sent + failed);
      finding(allocP, problemsP, "warning", text);
    }

    double fwd    = metric(&m, "ngsild_distop_forwarded_total");
    double fwdBad = metric(&m, "ngsild_distop_forward_failed_total");
    if (fwd > 0 || fwdBad > 0)
    {
      CorNode* fP = corTreeObject(allocP, "forwarding");
      corTreeChildAdd(fP, corTreeInteger(allocP, "forwarded", whole(fwd)));
      corTreeChildAdd(fP, corTreeInteger(allocP, "failed", whole(fwdBad)));
      corTreeChildAdd(outP, fP);
      if (fwdBad > 0)
      {
        utf8Printf(text, "%.0f forwards to context sources (registrations) failed", fwdBad);
        finding(allocP, problemsP, "warning", text);
      }
    }

    double sse = metric(&m, "ngsild_sse_streams");
    if (sse >= 0)
      corTreeChildAdd(outP, corTreeInteger(allocP, "sseStreams", whole(sse)));

    corTreeChildAdd(outP, corTreeString(allocP, "countersSince", "the broker's start"));
  }
  else
  {
    utf8Printf(text, "the metrics are not available: %s", adminWhy(&resp));
    finding(allocP, problemsP, "info", text);
  }

  if (problemsP->value.head == NULL)
    finding(allocP, problemsP, "ok", "nothing found that needs attention");
  corTreeChildAdd(outP, problemsP);

  return shapeResult(allocP, outP, false);
}



// -----------------------------------------------------------------------------
//
// secret - an option whose value is not shown
//
static bool secret(const char* name)
{
  return (strcasestr(name, "password") != NULL) || (strcasestr(name, "secret") != NULL) || (strcasestr(name, "token") != NULL) ||
         (strcasestr(name, "pwd") != NULL) || (strcasestr(name, "uri") != NULL) || (strcasestr(name, "apikey") != NULL) || (strcasestr(name, "credential") != NULL) || (strcasestr(name, "privatekey") != NULL);
}



// -----------------------------------------------------------------------------
//
// brokerConfig - the settings in effect: by default the ones not at their default; 'name' narrows, 'all' lists all
//
CorNode* brokerConfig(CorAlloc* allocP, CorNode* argsP)
{
  McpResponse resp;
  const char* name = str(argsP, "match");
  CorNode*    allP = (argsP != NULL) ? corTreeLookup(argsP, "all") : NULL;
  bool        all  = (allP != NULL) && (allP->type == CorBoolean) && (allP->value.b == true);

  if (!get(allocP, "/admin/config", NULL, &resp) || (resp.body == NULL))
    return (resp.status == 0) ? shapeBrokerError(allocP, &resp) : shapeError(allocP, "the configuration is not available: %s", adminWhy(&resp));

  CorNode* optionsP = corTreeLookup(resp.body, "options");
  if ((optionsP == NULL) || (optionsP->type != CorArray))
    return shapeError(allocP, "the broker's /admin/config has no 'options' array");

  CorNode* outP   = corTreeObject(allocP, NULL);
  CorNode* listP  = corTreeArray(allocP, "options");
  int      total  = 0;

  CorNode* next;
  for (CorNode* oP = optionsP->value.head; oP != NULL; oP = next)
  {
    const char* oName = str(oP, "name");

    next = oP->next;                             // oP may move to the answer's list
    const char* from  = str(oP, "from");

    ++total;
    if (oName == NULL)
      continue;
    if ((name != NULL) && (name[0] != 0))
    {
      const char* desc = str(oP, "description");
      if ((strcasestr(oName, name) == NULL) && ((desc == NULL) || (strcasestr(desc, name) == NULL)))
        continue;
    }
    else if ((all == false) && (from != NULL) && (strcmp(from, "default") == 0))
      continue;

    CorNode* vP = corTreeLookup(oP, "value");
    CorNode* sP = corTreeLookup(oP, "secret");
    if ((vP != NULL) && (secret(oName) || ((sP != NULL) && (sP->type == CorBoolean) && sP->value.b)) && (vP->type != CorNull) && (vP->type != CorBoolean))
    {
      corTreeChildRemove(oP, vP);
      corTreeChildAdd(oP, corTreeString(allocP, "value", "(set - not shown)"));
    }
    corTreeChildAdd(listP, oP);
  }

  corTreeChildAdd(outP, corTreeInteger(allocP, "options", total));
  corTreeChildAdd(outP, corTreeString(allocP, "shown", ((name != NULL) && (name[0] != 0)) ? "the options whose name or description has the text asked for" :
                                                         all ? "all" : "the ones not at their default (from: command line, environment, file) - all: true for every option"));
  listP->name = (char*) "list";
  corTreeChildAdd(outP, listP);

  return shapeResult(allocP, outP, false);
}



// -----------------------------------------------------------------------------
//
// brokerMetrics - the counters whose name has 'match' (Prometheus names), summed over their labels
//
CorNode* brokerMetrics(CorAlloc* allocP, CorNode* argsP)
{
  McpResponse resp;
  const char* match = str(argsP, "match");

  if (!get(allocP, "/admin/metrics", NULL, &resp) || (resp.text == NULL))
    return (resp.status == 0) ? shapeBrokerError(allocP, &resp) : shapeError(allocP, "the metrics are not available: %s", adminWhy(&resp));

  static Metrics m;
  metricsParse(resp.text, &m);

  CorNode* outP  = corTreeObject(allocP, NULL);
  CorNode* listP = corTreeObject(allocP, "metrics");
  int      n     = 0;

  for (int ix = 0; ix < m.n; ix++)
  {
    if (strstr(m.m[ix].name, "_bucket") != NULL)
      continue;
    if ((match != NULL) && (match[0] != 0) && (strstr(m.m[ix].name, match) == NULL))
      continue;
    corTreeChildAdd(listP, corTreeFloat(allocP, corAllocStrdup(allocP, m.m[ix].name), m.m[ix].value));
    ++n;
  }

  corTreeChildAdd(outP, corTreeString(allocP, "since", "the broker's start (counters); now (gauges: _size, _bytes, _streams, _paused)"));
  corTreeChildAdd(outP, listP);
  if (n == 0)
    corTreeChildAdd(outP, corTreeString(allocP, "note", "no metric has that in its name - call without 'match' to see them all"));

  return shapeResult(allocP, outP, false);
}



// -----------------------------------------------------------------------------
//
// listIndexes - the database indexes: of the current state and of the history
//
CorNode* listIndexes(CorAlloc* allocP, CorNode* argsP)
{
  (void) argsP;

  McpResponse resp;
  CorNode*    outP = corTreeObject(allocP, NULL);

  if (get(allocP, "/admin/indexes", NULL, &resp) && (resp.body != NULL))
  {
    resp.body->name = (char*) "indexes";
    corTreeChildAdd(outP, resp.body);
  }
  else if (resp.status == 0)
    return shapeBrokerError(allocP, &resp);
  else
    corTreeChildAdd(outP, corTreeString(allocP, "indexes", adminWhy(&resp)));

  if (get(allocP, "/admin/troeIndexes", NULL, &resp) && (resp.body != NULL))
  {
    resp.body->name = (char*) "historyIndexes";
    corTreeChildAdd(outP, resp.body);
  }
  else
    corTreeChildAdd(outP, corTreeString(allocP, "historyIndexes", "none - no history (TRoE) database, or not readable"));

  return shapeResult(allocP, outP, false);
}



// -----------------------------------------------------------------------------
//
// bridgeInventory - what a bridge holds: its devices and their Channels
//
CorNode* bridgeInventory(CorAlloc* allocP, CorNode* argsP)
{
  McpResponse resp;
  const char* bridge = str(argsP, "bridge");

  if ((bridge == NULL) || (bridge[0] == 0))
    return shapeError(allocP, "'bridge' is required - the bridge's name, as broker_status lists its plugins");

  McpStr path;
  strInit(&path, allocP, 128);
  strAdd(&path, encoded(allocP, "/admin/bridges/", bridge));
  strAdd(&path, "/inventory");

  if (!get(allocP, path.buf, NULL, &resp) || (resp.body == NULL))
    return (resp.status == 404) ? shapeError(allocP, "no bridge '%s' in this broker - broker_status lists the plugins loaded", bridge) : shapeBrokerError(allocP, &resp);

  shapeCut(allocP, resp.body);
  if (resp.body->type == CorObject)
    return shapeResult(allocP, resp.body, false);

  CorNode* outP = corTreeObject(allocP, NULL);
  resp.body->name = (char*) "inventory";
  corTreeChildAdd(outP, resp.body);
  return shapeResult(allocP, outP, false);
}



// -----------------------------------------------------------------------------
//
// check - one line of a diagnosis: { check, ok (true, false, or null: for information), detail }
//
static void check(CorAlloc* allocP, CorNode* listP, const char* what, int ok, const char* fmt, ...) __attribute__((format(printf, 5, 6)));

static void check(CorAlloc* allocP, CorNode* listP, const char* what, int ok, const char* fmt, ...)
{
  char    text[1024];
  va_list ap;

  va_start(ap, fmt);
  if (vsnprintf(text, sizeof(text), fmt, ap) >= (int) sizeof(text))
    text[utf8Len(text, sizeof(text) - 1)] = 0;
  va_end(ap);

  CorNode* cP = corTreeObject(allocP, NULL);
  corTreeChildAdd(cP, corTreeString(allocP, "check", what));
  if (ok < 0)
    corTreeChildAdd(cP, corTreeNull(allocP, "ok"));
  else
    corTreeChildAdd(cP, corTreeBoolean(allocP, "ok", ok != 0));
  corTreeChildAdd(cP, corTreeString(allocP, "detail", corAllocStrdup(allocP, text)));
  corTreeChildAdd(listP, cP);
}



// -----------------------------------------------------------------------------
//
// countOf - how many entities match a query (-1: the broker did not say); 'id' may be a list, with commas
//
static long long countOf(CorAlloc* allocP, const char* type, const char* id, const char* idPattern, const char* q, const char* scopeQ, CorNode* geoQP)
{
  McpStr      query;
  McpResponse resp;

  strInit(&query, allocP, 256);
  strAdd(&query, "count=true&limit=0");
  if (type != NULL)       { strAdd(&query, "&type=");      strAddUrlEncoded(&query, type, ",;|()"); }
  if (id != NULL)         { strAdd(&query, "&id=");        strAddUrlEncoded(&query, id, ":,"); }
  if (idPattern != NULL)  { strAdd(&query, "&idPattern="); strAddUrlEncoded(&query, idPattern, NULL); }
  if (q != NULL)          { strAdd(&query, "&q=");         strAddUrlEncoded(&query, q, NULL); }
  if (scopeQ != NULL)     { strAdd(&query, "&scopeQ=");    strAddUrlEncoded(&query, scopeQ, NULL); }
  if (geoQP != NULL)
  {
    const char* georel   = str(geoQP, "georel");
    const char* geometry = str(geoQP, "geometry");
    CorNode*    coordsP  = corTreeLookup(geoQP, "coordinates");
    const char* geoprop  = str(geoQP, "geoproperty");

    if ((georel != NULL) && (geometry != NULL) && (coordsP != NULL))
    {
      strAdd(&query, "&georel=");      strAddUrlEncoded(&query, georel, NULL);
      strAdd(&query, "&geometry=");    strAddUrlEncoded(&query, geometry, NULL);
      strAdd(&query, "&coordinates="); strAddUrlEncoded(&query, (coordsP->type == CorString) ? coordsP->value.s : shapeRender(allocP, coordsP), NULL);
      if (geoprop != NULL) { strAdd(&query, "&geoproperty="); strAddUrlEncoded(&query, geoprop, NULL); }
    }
  }

  if (!get(allocP, "/entities", query.buf, &resp))
    return -1;
  return resp.count;
}



// -----------------------------------------------------------------------------
//
// isoNow - the time now, as NGSI-LD writes it (seconds, Z)
//
static void isoNow(char* buf, int size)
{
  time_t    now = time(NULL);
  struct tm tm;
  gmtime_r(&now, &tm);
  strftime(buf, size, "%Y-%m-%dT%H:%M:%SZ", &tm);
}



// -----------------------------------------------------------------------------
//
// listOf - a member that is a string, or an array of strings: one string, the array's with 'separator' between; NULL: neither
//
static const char* listOf(CorAlloc* allocP, CorNode* objectP, const char* name, const char* separator)
{
  CorNode* nP = corTreeLookup(objectP, name);

  if ((nP == NULL) || (nP->type != CorArray))
    return str(objectP, name);

  McpStr list;
  strInit(&list, allocP, 128);
  for (CorNode* iP = nP->value.head; iP != NULL; iP = iP->next)
  {
    if (iP->type != CorString)
      continue;
    if (list.len > 0)
      strAdd(&list, separator);
    strAdd(&list, iP->value.s);
  }
  return list.buf;
}



// -----------------------------------------------------------------------------
//
// arrayHas - a string array has 's'
//
static bool arrayHas(CorNode* arrayP, const char* s)
{
  for (CorNode* iP = ((arrayP != NULL) && (arrayP->type == CorArray)) ? arrayP->value.head : NULL; iP != NULL; iP = iP->next)
  {
    if ((iP->type == CorString) && (strcmp(iP->value.s, s) == 0))
      return true;
  }
  return false;
}



// -----------------------------------------------------------------------------
//
// has - a member is the string 's', or an array of strings with it
//
static bool has(CorNode* objectP, const char* name, const char* s)
{
  const char* value = str(objectP, name);
  return (value != NULL) ? (strcmp(value, s) == 0) : arrayHas(corTreeLookup(objectP, name), s);
}



// -----------------------------------------------------------------------------
//
// selects - an EntitySelector of a subscription selects the entity: by its id (stronger than the idPattern) or
// idPattern, and by its type - a name is compared here, a type selection (A|B, (A;B)) is asked of the broker
//
static bool selects(CorAlloc* allocP, CorNode* selectorP, CorNode* entityP, const char* entityId)
{
  const char* type      = str(selectorP, "type");
  const char* idPattern = str(selectorP, "idPattern");

  if (corTreeLookup(selectorP, "id") != NULL)
  {
    if (has(selectorP, "id", entityId) == false)
      return false;
  }
  else if (idPattern != NULL)
  {
    regex_t re;
    if (regcomp(&re, idPattern, REG_EXTENDED | REG_NOSUB) != 0)
      return false;
    bool m = (regexec(&re, entityId, 0, NULL, 0) == 0);
    regfree(&re);
    if (m == false)
      return false;
  }

  if ((type == NULL) || (strcmp(type, "*") == 0) || has(entityP, "type", type))
    return true;
  return (strpbrk(type, ",;|()") != NULL) && (countOf(allocP, type, entityId, NULL, NULL, NULL, NULL) > 0);
}



// -----------------------------------------------------------------------------
//
// modifiedAtOf - when an attribute last changed: of several instances (datasetId), the last; NULL: not said
//
static const char* modifiedAtOf(CorNode* attrP)
{
  if (attrP->type != CorArray)
    return str(attrP, "modifiedAt");

  const char* last = NULL;
  for (CorNode* iP = attrP->value.head; iP != NULL; iP = iP->next)
  {
    const char* modified = str(iP, "modifiedAt");
    if ((modified != NULL) && ((last == NULL) || (strcmp(modified, last) > 0)))
      last = modified;
  }
  return last;
}



// -----------------------------------------------------------------------------
//
// diagnoseSubscription - why a subscription does (not) notify: its state, its delivery, whether anything matches
// it now, and - with 'entityId' - whether that entity does, and whether it changed since the subscription exists
//
CorNode* diagnoseSubscription(CorAlloc* allocP, CorNode* argsP)
{
  McpResponse resp;
  const char* id       = str(argsP, "id");
  const char* entityId = str(argsP, "entityId");
  char        now[32];

  if ((id == NULL) || (id[0] == 0))
    return shapeError(allocP, "'id' is required - the subscription's id, as list_subscriptions shows it");

  isoNow(now, sizeof(now));

  if (!get(allocP, encoded(allocP, "/subscriptions/", id), "options=sysAttrs", &resp) || (resp.body == NULL) || (resp.body->type != CorObject))
  {
    if (resp.status == 404)
      return shapeError(allocP, "no subscription '%s' in this tenant - list_subscriptions shows the ones there are", id);
    return shapeBrokerError(allocP, &resp);
  }

  CorNode* subP      = resp.body;
  CorNode* outP      = corTreeObject(allocP, NULL);
  CorNode* checksP   = corTreeArray(allocP, "checks");
  CorNode* notifP    = corTreeLookup(subP, "notification");
  CorNode* entitiesP = corTreeLookup(subP, "entities");
  CorNode* watchedP  = corTreeLookup(subP, "watchedAttributes");
  CorNode* triggerP  = corTreeLookup(subP, "notificationTrigger");
  CorNode* geoQP     = corTreeLookup(subP, "geoQ");
  const char* q        = str(subP, "q");
  const char* scopeQ   = str(subP, "scopeQ");
  const char* status   = str(subP, "status");
  const char* expires  = str(subP, "expiresAt");
  const char* created  = str(subP, "createdAt");
  CorNode*    activeP  = corTreeLookup(subP, "isActive");

  corTreeChildAdd(outP, corTreeString(allocP, "subscription", id));
  subP->name = (char*) "definition";             // cut short below, when all of it has been checked
  corTreeChildAdd(outP, subP);

  //
  // 1. Its state
  //
  bool inactive = ((status != NULL) && (strcmp(status, "active") != 0)) || ((activeP != NULL) && (activeP->type == CorBoolean) && (activeP->value.b == false));
  check(allocP, checksP, "status", !inactive, "%s%s", (status != NULL) ? status : "(no status)",
        inactive ? " - a subscription notifies only while active (isActive true, status active)" : "");

  if (expires != NULL)
  {
    bool expired = strncmp(expires, now, 19) < 0;
    check(allocP, checksP, "expiresAt", !expired, "%s%s", expires, expired ? " - expired: it no longer notifies" : " - not yet");
  }

  //
  // 2. Where it notifies, and how delivery went
  //
  CorNode*    endpointP = (notifP != NULL) ? corTreeLookup(notifP, "endpoint") : NULL;
  const char* uri       = str(endpointP, "uri");
  if (uri == NULL)
    check(allocP, checksP, "endpoint", 0, "no notification.endpoint.uri");
  else if (strstr(uri, "example.org") || strstr(uri, "example.com") || strstr(uri, "example.net"))
    check(allocP, checksP, "endpoint", 0, "%s - a placeholder domain: no receiver is there", uri);
  else if (strstr(uri, "://localhost") || strstr(uri, "://127.") || strstr(uri, "://[::1]"))
    check(allocP, checksP, "endpoint", -1, "%s - 'localhost' is the broker's own machine: the receiver must run there, not on the user's", uri);
  else
    check(allocP, checksP, "endpoint", -1, "%s - the broker must be able to reach it (network, firewall, TLS)", uri);

  double      sent        = num(notifP, "timesSent", -1);
  double      failed      = num(notifP, "timesFailed", -1);
  const char* lastNotif   = str(notifP, "lastNotification");
  const char* lastFailure = str(notifP, "lastFailure");
  const char* lastSuccess = str(notifP, "lastSuccess");
  const char* nStatus     = str(notifP, "status");
  const char* reason      = str(notifP, "lastErrorReason");

  if ((sent < 0) && (lastNotif == NULL) && (lastFailure == NULL) && (lastSuccess == NULL))
    check(allocP, checksP, "delivery", -1, "the broker shows no notification attempt for it yet (its statistics are written every few seconds)");
  else
  {
    bool failing = (lastFailure != NULL) && ((lastSuccess == NULL) || (strcmp(lastFailure, lastSuccess) > 0));
    check(allocP, checksP, "delivery", !failing, "timesSent %.0f, timesFailed %.0f, lastNotification %s, lastSuccess %s, lastFailure %s%s%s%s",
          (sent < 0) ? 0 : sent, (failed < 0) ? 0 : failed, lastNotif ? lastNotif : "-", lastSuccess ? lastSuccess : "-", lastFailure ? lastFailure : "-",
          nStatus ? ", status " : "", nStatus ? nStatus : "", failing ? (reason ? " - failing now" : " - failing now: the receiver did not take the last one") : "");
    if (reason != NULL)
      check(allocP, checksP, "lastErrorReason", 0, "%s", reason);
  }

  //
  // 3. What it watches, and whether anything matches now
  //
  McpStr types;
  strInit(&types, allocP, 128);

  for (CorNode* eP = ((entitiesP != NULL) && (entitiesP->type == CorArray)) ? entitiesP->value.head : NULL; eP != NULL; eP = eP->next)
  {
    const char* type      = str(eP, "type");
    const char* eid       = listOf(allocP, eP, "id", ",");
    const char* idPattern = (eid == NULL) ? str(eP, "idPattern") : NULL;
    long long   n         = countOf(allocP, type, eid, idPattern, NULL, NULL, NULL);

    if (type != NULL)
    {
      if (types.len > 0)
        strAdd(&types, ",");
      strAdd(&types, type);
    }

    if (n < 0)
    {
      check(allocP, checksP, "entities", -1, "type %s%s%s%s%s: the broker did not count them", type ? type : "(any)",
            eid ? ", id " : "", eid ? eid : "", idPattern ? ", idPattern " : "", idPattern ? idPattern : "");
      continue;
    }
    check(allocP, checksP, "entities", (n > 0), "type %s%s%s%s%s: %lld entit%s now%s", type ? type : "(any)",
          eid ? ", id " : "", eid ? eid : "", idPattern ? ", idPattern " : "", idPattern ? idPattern : "",
          n, (n == 1) ? "y" : "ies", (n == 0) ? " - nothing of that kind exists: check the type name (and the @context it was created with)" : "");
  }

  if ((q != NULL) || (scopeQ != NULL) || (geoQP != NULL))
  {
    long long n = countOf(allocP, (types.len > 0) ? types.buf : NULL, NULL, NULL, q, scopeQ, geoQP);
    if (n < 0)
      check(allocP, checksP, "filters", -1, "%s%s%s%s%s: the broker did not count the entities that match", q ? "q " : "", q ? q : "", scopeQ ? " scopeQ " : "",
            scopeQ ? scopeQ : "", geoQP ? " geoQ" : "");
    else
      check(allocP, checksP, "filters", (n > 0) ? 1 : -1, "%s%s%s%s%s: %lld entit%s match now%s", q ? "q " : "", q ? q : "", scopeQ ? " scopeQ " : "", scopeQ ? scopeQ : "",
          geoQP ? " geoQ" : "", n, (n == 1) ? "y" : "ies",
          (n == 0) ? " - none: a notification comes only once an entity changes so that it matches" : " - a notification comes when one of them changes (per its triggers)");
  }

  if ((watchedP != NULL) && (watchedP->type == CorArray) && (types.len > 0))
  {
    for (CorNode* aP = watchedP->value.head; aP != NULL; aP = aP->next)
    {
      if (aP->type != CorString)
        continue;
      long long n = countOf(allocP, types.buf, NULL, NULL, aP->value.s, NULL, NULL);    // q 'attr': the ones that have it
      if (n < 0)
        check(allocP, checksP, "watchedAttribute", -1, "%s: the broker did not count the entities that have it", aP->value.s);
      else
        check(allocP, checksP, "watchedAttribute", (n > 0), "%s: %lld entit%s of the types have it%s", aP->value.s, n, (n == 1) ? "y" : "ies",
            (n == 0) ? " - none has it: the name may be wrong, or expanded with another @context than the data's" : "");
    }
  }

  if ((triggerP != NULL) && (triggerP->type == CorArray))
  {
    char list[512] = "";
    for (CorNode* tP = triggerP->value.head; tP != NULL; tP = tP->next)
    {
      if (tP->type == CorString)
        snprintf(list + strlen(list), sizeof(list) - strlen(list), "%s%s", (list[0] != 0) ? ", " : "", tP->value.s);
    }
    bool creates = arrayHas(triggerP, "entityCreated") || arrayHas(triggerP, "attributeCreated");
    check(allocP, checksP, "notificationTrigger", -1, "%s%s", list,
          creates ? "" : " - not on creation: a new entity does not notify until it is updated");
  }

  double      ti       = num(subP, "timeInterval", -1);
  double      thr      = num(subP, "throttling", -1);
  if (ti > 0)
    check(allocP, checksP, "timeInterval", -1, "every %.0f s - periodic: it notifies on time, not on change", ti);
  if (thr > 0)
    check(allocP, checksP, "throttling", -1, "at most one notification every %.0f s - changes in between are not notified on their own", thr);

  const char* subContext = str(subP, "jsonldContext");
  if ((subContext != NULL) && (mcpSession.context != NULL) && (strcmp(subContext, mcpSession.context) != 0))
    check(allocP, checksP, "@context", -1, "the subscription was made with %s, this session reads with %s - its type and attribute names expand with its own", subContext, mcpSession.context);

  //
  // 4. One entity: does it match, and did it change since the subscription exists?
  //
  if ((entityId != NULL) && (entityId[0] != 0))
  {
    McpResponse er;

    if (!get(allocP, encoded(allocP, "/entities/", entityId), "options=sysAttrs", &er) || (er.body == NULL) || (er.body->type != CorObject))
      check(allocP, checksP, "entity", 0, "%s: %s", entityId, (er.status == 404) ? "not in this tenant" : "not readable");
    else
    {
      const char* etype   = listOf(allocP, er.body, "type", ", ");
      bool        matched = false;

      for (CorNode* eP = ((entitiesP != NULL) && (entitiesP->type == CorArray)) ? entitiesP->value.head : NULL; eP != NULL; eP = eP->next)
      {
        matched = matched || selects(allocP, eP, er.body, entityId);
      }
      check(allocP, checksP, "entity.selected", matched, "%s (type %s)%s", entityId, etype ? etype : "?",
            matched ? " is one of the entities it watches" : " is not: its type or id is not in the subscription's 'entities'");

      if ((matched == true) && ((q != NULL) || (scopeQ != NULL) || (geoQP != NULL)))
      {
        long long n = countOf(allocP, str(er.body, "type"), entityId, NULL, q, scopeQ, geoQP);
        check(allocP, checksP, "entity.filters", (n < 0) ? -1 : (n > 0), "%s", (n < 0) ? "the broker did not say whether it matches the subscription's q / scopeQ / geoQ" : (n > 0) ? "it matches the subscription's q / scopeQ / geoQ now" :
              "it does not match the subscription's q / scopeQ / geoQ now - no notification while it does not");
      }

      //
      // The watched attributes: present, and changed after the subscription was made?
      //
      for (CorNode* aP = ((watchedP != NULL) && (watchedP->type == CorArray)) ? watchedP->value.head : NULL; aP != NULL; aP = aP->next)
      {
        if (aP->type != CorString)
          continue;
        CorNode* attrP = corTreeLookup(er.body, aP->value.s);
        if (attrP == NULL)
        {
          check(allocP, checksP, "entity.watchedAttribute", 0, "%s: the entity does not have it", aP->value.s);
          continue;
        }
        const char* modified = modifiedAtOf(attrP);
        if ((modified != NULL) && (created != NULL))
        {
          bool before = strcmp(modified, created) < 0;     // both the broker's own ISO 8601 UTC, same precision
          check(allocP, checksP, "entity.watchedAttribute", !before, "%s: last changed %s, the subscription made %s%s", aP->value.s, modified, created,
                before ? " - before the subscription existed: it has not changed since, so nothing was notified" : " - after: that change should have notified");
        }
        else
          check(allocP, checksP, "entity.watchedAttribute", 1, "%s: present%s", aP->value.s, modified ? "" : " (no modifiedAt to compare)");
      }
    }
  }

  shapeCut(allocP, subP);
  corTreeChildAdd(outP, checksP);

  //
  // The verdict: the failed checks, in order
  //
  int fails = 0;
  for (CorNode* cP = checksP->value.head; cP != NULL; cP = cP->next)
  {
    CorNode* okP = corTreeLookup(cP, "ok");
    if ((okP != NULL) && (okP->type == CorBoolean) && (okP->value.b == false))
      ++fails;
  }
  corTreeChildAdd(outP, corTreeString(allocP, "summary", (fails == 0) ?
                  "no check failed - if it still does not notify: did a watched attribute of a matching entity change since it was made (entityId tells), and can the broker reach the endpoint?" :
                  "the checks with ok false are why - the first one first"));

  return shapeResult(allocP, outP, false);
}



// -----------------------------------------------------------------------------
//
// readLog - the broker's recent log: GET /admin/log/lines (coraine 0.8 - the lines it keeps in memory)
//
CorNode* readLog(CorAlloc* allocP, CorNode* argsP)
{
  McpResponse resp;
  McpStr      q;
  const char* types = str(argsP, "types");
  const char* match = str(argsP, "match");
  const char* since = str(argsP, "since");
  double      lines = num(argsP, "lines", 50);

  strInit(&q, allocP, 256);
  char n[32];
  snprintf(n, sizeof(n), "lines=%d", (lines < 1) ? 1 : (lines > 500) ? 500 : (int) lines);
  strAdd(&q, n);
  if ((types != NULL) && (types[0] != 0)) { strAdd(&q, "&types="); strAddUrlEncoded(&q, types, ""); }
  if ((match != NULL) && (match[0] != 0)) { strAdd(&q, "&match="); strAddUrlEncoded(&q, match, ""); }
  if ((since != NULL) && (since[0] != 0)) { strAdd(&q, "&since="); strAddUrlEncoded(&q, since, ":"); }

  if (!get(allocP, "/admin/log/lines", q.buf, &resp) || (resp.body == NULL) || (resp.body->type != CorObject))
  {
    if (resp.status == 0)
      return shapeBrokerError(allocP, &resp);
    if ((resp.status == 404) || (resp.status == 405) || (resp.status == 501))
      return shapeError(allocP, "this broker cannot show its log: GET /admin/log/lines is coraine 0.8 and later, with the admin API (--apiPlugins admin) and COR_FEATURE_LOG_LINES (%d)", resp.status);
    if (resp.status == 409)
      return shapeError(allocP, "the broker keeps no log in memory: it runs with --logLines 0");
    if (resp.status == 400)
      return shapeError(allocP, "the broker refused the parameters: %s", (resp.text != NULL) ? resp.text : "400");
    return shapeError(allocP, "the log is not available: %s", adminWhy(&resp));
  }

  CorNode* matchedP = corTreeLookup(resp.body, "matched");
  CorNode* linesP   = corTreeLookup(resp.body, "lines");
  int      matched  = ((matchedP != NULL) && (matchedP->type == CorInt)) ? (int) matchedP->value.i : -1;
  int      shown    = 0;

  if ((linesP != NULL) && (linesP->type == CorArray))
    for (CorNode* lP = linesP->value.head; lP != NULL; lP = lP->next)
      ++shown;

  corTreeChildAdd(resp.body, corTreeString(allocP, "note",
    (matched > shown) ? "the newest of the lines that match - since, types or match for others; the broker keeps only its recent log (--logLines)" :
    "oldest first; each line: its UTC time, its type (E error, W warning, I info, V verbose, T trace), the source file and function, the message"));

  return shapeResult(allocP, resp.body, false);
}



// -----------------------------------------------------------------------------
//
// Option - an option of /admin/config: its value as text ("" when none), where it came from
//
typedef struct Option
{
  const char* value;
  const char* from;
  bool        found;
} Option;

static Option option(CorAlloc* allocP, CorNode* optionsP, const char* name)
{
  Option o = { "", NULL, false };

  for (CorNode* oP = optionsP->value.head; oP != NULL; oP = oP->next)
  {
    const char* oName = str(oP, "name");
    if ((oName == NULL) || (strcmp(oName, name) != 0))
      continue;
    CorNode* vP = corTreeLookup(oP, "value");
    o.found = true;
    o.from  = str(oP, "from");
    if (vP == NULL)                 o.value = "";
    else if (vP->type == CorString) o.value = vP->value.s;
    else if (vP->type == CorBoolean) o.value = vP->value.b ? "true" : "";
    else if (vP->type == CorInt)    { char* b = corAlloc(allocP, 24); snprintf(b, 24, "%lld", (long long) vP->value.i); o.value = (vP->value.i == 0) ? "" : b; }
    else                            o.value = "";
    return o;
  }
  return o;
}

static bool set(Option* oP)
{
  return (oP->value[0] != 0);
}

static bool onCommandLine(Option* oP)
{
  return (oP->from != NULL) && ((strcmp(oP->from, "longOption") == 0) || (strcmp(oP->from, "shortOption") == 0));
}



// -----------------------------------------------------------------------------
//
// securityReview - who can do what with this broker, from its configuration: the findings, each with why and the fix
//
CorNode* securityReview(CorAlloc* allocP, CorNode* argsP)
{
  McpResponse resp;
  (void) argsP;

  if (!get(allocP, "/admin/config", NULL, &resp) || (resp.body == NULL))
    return (resp.status == 0) ? shapeBrokerError(allocP, &resp) : shapeError(allocP, "the configuration is not available: %s", adminWhy(&resp));

  CorNode* optionsP = corTreeLookup(resp.body, "options");
  if ((optionsP == NULL) || (optionsP->type != CorArray))
    return shapeError(allocP, "the broker's /admin/config has no 'options' array");

  Option port        = option(allocP, optionsP, "--port");
  Option auth        = option(allocP, optionsP, "--auth");
  Option apiPlugins  = option(allocP, optionsP, "--apiPlugins");
  Option https       = option(allocP, optionsP, "--https");
  Option cors        = option(allocP, optionsP, "--corsOrigin");
  Option insecure    = option(allocP, optionsP, "--insecureNotif");
  Option papPort     = option(allocP, optionsP, "--policyApiPort");
  Option papHost     = option(allocP, optionsP, "--policyApiHost");
  Option corPort     = option(allocP, optionsP, "--corPort");
  Option healthPort  = option(allocP, optionsP, "--healthPort");
  Option transports  = option(allocP, optionsP, "--transports");
  Option dbHost      = option(allocP, optionsP, "--dbHost");
  Option dbUser      = option(allocP, optionsP, "--dbUser");
  Option dbURI       = option(allocP, optionsP, "--dbURI");
  Option dbPwd       = option(allocP, optionsP, "--dbPwd");
  Option troePwd     = option(allocP, optionsP, "--troePwd");
  Option troeHost    = option(allocP, optionsP, "--troeHost");
  Option troeUser    = option(allocP, optionsP, "--troeUser");
  Option troe        = option(allocP, optionsP, "--troe");

  CorNode*  outP   = corTreeObject(allocP, NULL);
  CorNode*  listP  = corTreeArray(allocP, "findings");
  char      b[1024];
  bool      admin  = (strstr(apiPlugins.value, "admin") != NULL);
  bool      noAuth = !set(&auth);
  int       high   = 0;

  //
  // Who can read and write
  //
  if (noAuth)
  {
    utf8Printf(b, "No auth plugin (--auth): whoever reaches port %s can read, create, change and delete every entity, subscription and registration, in every tenant%s. The broker listens on every address of the machine. Fix: --auth oidc (an OpenID provider's tokens and roles) or --auth fdsc (a Data Space Connector's), or a gateway in front that checks tokens and a firewall that lets only it reach the port (authorization.md)",
             set(&port) ? port.value : "1026", admin ? " - and use the admin API: change log levels, declare and drop indexes, read the configuration and the log" : "");
    finding(allocP, listP, "high", b);
    ++high;
  }
  else
  {
    utf8Printf(b, "Auth plugin %s: every request is asked (HTTP, cor://, each WebSocket message) - authenticated, authorized, and entity by entity; a notification is sent only with what its subscription's owner may read (authorization.md § 2.1)", auth.value);
    finding(allocP, listP, "ok", b);
  }

  //
  // On the wire
  //
  if (!set(&https))
  {
    if (!noAuth)
      finding(allocP, listP, "medium", "No HTTPS (--https): the clients' tokens cross the network in clear - anyone on the path can take one and use it. Fix: --https with --key and --cert, or a TLS proxy in front, the broker's port then reachable only from it");
    else
      finding(allocP, listP, "info", "No HTTPS (--https): requests and answers cross the network in clear. With TLS in a proxy in front, that is fine when only the proxy reaches the port");
  }
  else
    finding(allocP, listP, "ok", "HTTPS on the NGSI-LD port (--https)");

  if (strcmp(cors.value, "__ALL") == 0)
    finding(allocP, listP, noAuth ? "high" : "medium", noAuth ? "CORS for any origin (--corsOrigin __ALL) with no auth: any web page a user of this network opens can read and write the broker from their browser. Fix: --corsOrigin the one origin of your web app, or none" :
                                                                "CORS for any origin (--corsOrigin __ALL): any web page can call the broker from a browser - with a token it has. Fix: --corsOrigin the origin of your web app");
  if (set(&insecure))
    finding(allocP, listP, "medium", "--insecureNotif: every outgoing HTTPS request (notifications, forwards) accepts any certificate - a receiver can be impersonated. Fix: the receivers' CA in the system's trust store, and the option off");

  //
  // The other ports
  //
  if (set(&papPort))
  {
    bool local = (strcmp(papHost.value, "127.0.0.1") == 0) || (strcmp(papHost.value, "::1") == 0) || (strcmp(papHost.value, "localhost") == 0);
    utf8Printf(b, "The policy API (the ODRL policies fdsc.so decides with) on port %s, listening on %s%s", papPort.value, set(&papHost) ? papHost.value : "127.0.0.1",
             local ? " - this machine only" : ": whoever reaches it can change the policies, so who may do what. Fix: --policyApiHost 127.0.0.1, or a firewall");
    finding(allocP, listP, local ? "ok" : "high", b);
    high += local ? 0 : 1;
  }
  if (set(&corPort))
  {
    utf8Printf(b, "cor:// on port %s, every address (IPv4 and IPv6) - the same API as HTTP, %s", corPort.value, noAuth ? "with no auth either" : "asked of the auth plugin as HTTP is");
    finding(allocP, listP, noAuth ? "high" : "info", b);
  }
  if (set(&healthPort))
  {
    utf8Printf(b, "The health port %s is outside the auth plugin: /live, /ready and a report (no data) - keep it to the orchestrator's network", healthPort.value);
    finding(allocP, listP, "info", b);
  }
  if (set(&transports))
  {
    utf8Printf(b, "Transports %s: the API over WebSocket - each message carries its own Authorization%s", transports.value, noAuth ? "; with no auth, none is checked" : ", checked as a request");
    finding(allocP, listP, noAuth ? "medium" : "info", b);
  }

  //
  // The stores
  //
  if (dbHost.found && !set(&dbURI) && !set(&dbUser))
  {
    bool local = !set(&dbHost) || (strcmp(dbHost.value, "localhost") == 0) || (strcmp(dbHost.value, "127.0.0.1") == 0);
    utf8Printf(b, "MongoDB at %s without credentials (--dbUser, --dbURI): whoever reaches it reads and writes the data directly, around the broker and its auth%s",
             set(&dbHost) ? dbHost.value : "localhost", local ? " - on this machine; keep MongoDB bound to localhost" : ". Fix: a MongoDB user for the broker (--dbUser, --dbPwd) and MongoDB's own auth on");
    finding(allocP, listP, local ? "medium" : "high", b);
    high += local ? 0 : 1;
  }
  if ((strcmp(troe.value, "timescale") == 0) && !set(&troeUser))
  {
    utf8Printf(b, "TimescaleDB at %s with no --troeUser: the history is reached with the default user", set(&troeHost) ? troeHost.value : "localhost");
    finding(allocP, listP, "medium", b);
  }
  if ((set(&dbPwd) && onCommandLine(&dbPwd)) || (set(&troePwd) && onCommandLine(&troePwd)) || (set(&dbURI) && onCommandLine(&dbURI)))
    finding(allocP, listP, "medium", "A database password on the command line (--dbPwd, --troePwd or --dbURI): every user of the machine sees it in ps. Fix: the environment variable (CORAINE_DBPWD ...) or the configuration file, mode 600");

  corTreeChildAdd(outP, corTreeString(allocP, "summary", (high > 0) ? "not safe to expose: see the high findings" : noAuth ? "no auth - only for a closed network" : "no high finding"));
  corTreeChildAdd(outP, listP);
  corTreeChildAdd(outP, corTreeString(allocP, "notChecked", "the network around the broker (firewall, proxy, TLS in front), the OpenID provider's or the connector's own set-up, the roles and policies themselves - ask the user about these"));

  return shapeResult(allocP, outP, false);
}



// -----------------------------------------------------------------------------
//
// diagnoseDevice - why a device's values do not arrive: the Bridges (a plugin not loaded), the Channels that map
// the entity (dormant, never a sample, payloads refused, outbound only), the attribute's value ("uninitialized":
// no sample yet) and when it came, the bridge's errors in the log
//
CorNode* diagnoseDevice(CorAlloc* allocP, CorNode* argsP)
{
  const char* id   = str(argsP, "entity");
  const char* attr = str(argsP, "attribute");

  if ((id == NULL) || (id[0] == 0))
    return shapeError(allocP, "'entity' is required: the id of the entity the device's values should reach");

  McpResponse resp;
  CorNode*    outP    = corTreeObject(allocP, NULL);
  CorNode*    checksP = corTreeArray(allocP, "checks");
  CorNode*    chP     = corTreeArray(allocP, "channels");
  char        b[1024];
  const char* bridgeOfIt = NULL;

  //
  // The Bridges
  //
  if (!get(allocP, "/bridges", NULL, &resp) || (resp.body == NULL) || (resp.body->type != CorArray))
  {
    if (resp.status == 0)
      return shapeBrokerError(allocP, &resp);
    return shapeError(allocP, "this broker has no bridges API (GET /ngsi-ld/v1/bridges answered %d): not a coraine with bridges", resp.status);
  }

  CorNode* bridgesP = resp.body;
  int      nBridges = 0;
  for (CorNode* bP = bridgesP->value.head; bP != NULL; bP = bP->next)
  {
    const char* bId    = str(bP, "id");
    const char* status = str(bP, "status");
    ++nBridges;
    if ((status != NULL) && (strcmp(status, "available") != 0))
    {
      utf8Printf(b, "%s is %s - its plugin is not on --bridges, or it could not start; none of its Channels carries anything", bId ? bId : "a bridge", status);
      check(allocP, checksP, "bridge", 0, "%s", b);
    }
  }
  if (nBridges == 0)
    check(allocP, checksP, "bridges", 0, "%s", "the broker has no Bridge - no --bridges, or no --bridgeConfig naming one: no device's values come in through a bridge");

  //
  // The Channels on the entity (DataChannels too, where the broker has them)
  //
  int nCh = 0;
  const char* lists[] = { "/channels", "/dataChannels", NULL };
  for (int lx = 0; lists[lx] != NULL; lx++)
  {
    if (!get(allocP, lists[lx], NULL, &resp) || (resp.body == NULL) || (resp.body->type != CorArray))
      continue;

    for (CorNode* cP = resp.body->value.head; cP != NULL; cP = cP->next)
    {
      CorNode*    eP   = corTreeLookup(cP, "entity");
      const char* eId  = (eP != NULL) ? str(eP, "id") : NULL;
      const char* a    = str(cP, "entityAttribute");
      if ((eId == NULL) || (strcmp(eId, id) != 0))
        continue;
      if ((attr != NULL) && (attr[0] != 0) && (a != NULL) && (strcmp(a, attr) != 0) && (strstr(a, attr) == NULL))
        continue;

      ++nCh;
      const char* cId    = str(cP, "id");
      const char* status = str(cP, "status");
      const char* why    = str(cP, "statusReason");
      const char* dir    = str(cP, "channelDirection");
      const char* target = str(cP, "channelTarget");
      double      in     = num(cP, "samplesIn", -1);
      double      refused = num(cP, "payloadsRefused", 0);
      CorNode*    discP  = corTreeLookup(cP, "endpointDiscovered");

      bridgeOfIt = str(cP, "bridgeId");

      CorNode* sumP = corTreeObject(allocP, NULL);
      corTreeChildAdd(sumP, corTreeString(allocP, "id", cId ? cId : ""));
      corTreeChildAdd(sumP, corTreeString(allocP, "attribute", a ? a : ""));
      corTreeChildAdd(sumP, corTreeString(allocP, "endpoint", target ? target : ""));
      corTreeChildAdd(sumP, corTreeString(allocP, "direction", dir ? dir : "both"));
      corTreeChildAdd(sumP, corTreeString(allocP, "status", status ? status : ""));
      if (why != NULL) corTreeChildAdd(sumP, corTreeString(allocP, "statusReason", why));
      if (in >= 0)     corTreeChildAdd(sumP, corTreeInteger(allocP, "samplesIn", whole(in)));
      corTreeChildAdd(chP, sumP);

      utf8Printf(b, "%s (%s <- %s): %s%s%s", cId ? cId : "", a ? a : "", target ? target : "", status ? status : "?", why ? " - " : "", why ? why : "");
      check(allocP, checksP, "channel.status", (status != NULL) && (strcmp(status, "available") == 0), "%s", b);
      if ((dir != NULL) && (strcmp(dir, "out") == 0))
        check(allocP, checksP, "channel.direction", 0, "%s carries the attribute OUT to the device only - nothing comes in on it", cId ? cId : "");
      else if (in == 0)
        check(allocP, checksP, "channel.samplesIn", 0, "%s: no sample has come in on %s since the broker started%s", cId ? cId : "", target ? target : "its endpoint",
              ((discP != NULL) && (discP->type == CorBoolean) && discP->value.b) ? " (the endpoint was discovered: the device is there, and silent)" : " - the device does not publish there: the topic or address, the device, the network");
      else if (in > 0)
        check(allocP, checksP, "channel.samplesIn", 1, "%s: %.0f samples in since the broker started", cId ? cId : "", in);
      if (refused > 0)
        check(allocP, checksP, "channel.payloadsRefused", 0, "%s: %.0f payloads refused by the payload check - they come in and are not stored (the value's type or range)", cId ? cId : "", refused);
    }
  }

  if (nCh == 0)
    check(allocP, checksP, "channels", 0, "no Channel maps %s%s%s - values come in only on a mapped endpoint (--bridgeConfig, 'ngsild' section); an unmapped one lands on the bridge's catch-all entity (urn:ngsi-ld:<bridge>:default)",
          id, attr ? " " : "", attr ? attr : "");

  //
  // The bridge's errors and warnings in the log (coraine 0.8+) - before the requests below, which log their own
  //
  const char* bridgeName = NULL;
  if (bridgeOfIt != NULL)
  {
    const char* colon = strrchr(bridgeOfIt, ':');
    bridgeName = (colon != NULL) ? colon + 1 : bridgeOfIt;
  }
  McpStr lq;
  strInit(&lq, allocP, 128);
  strAdd(&lq, "lines=10&types=EW");
  if (bridgeName != NULL) { strAdd(&lq, "&match="); strAddUrlEncoded(&lq, bridgeName, ""); }
  if ((bridgeName != NULL) && get(allocP, "/admin/log/lines", lq.buf, &resp) && (resp.body != NULL))
  {
    CorNode* linesP = corTreeLookup(resp.body, "lines");
    if (linesP != NULL)
    {
      linesP->name = (char*) "logErrors";
      corTreeChildRemove(resp.body, linesP);
      corTreeChildAdd(outP, linesP);
    }
  }

  //
  // The attribute's value, and when
  //
  char* path = encoded(allocP, "/entities/", id);
  McpStr q;
  strInit(&q, allocP, 128);
  strAdd(&q, "options=sysAttrs");
  if ((attr != NULL) && (attr[0] != 0)) { strAdd(&q, "&attrs="); strAddUrlEncoded(&q, attr, ""); }

  if (!get(allocP, path, q.buf, &resp) || (resp.body == NULL) || (resp.body->type != CorObject))
    check(allocP, checksP, "entity", 0, "%s: %s", id, (resp.status == 404) ? "no such entity - a mapped attribute exists from the broker's start: the Channel names another id, or another tenant" : "could not be read");
  else
  {
    for (CorNode* aP = resp.body->value.head; aP != NULL; aP = aP->next)
    {
      if (aP->type != CorObject)
        continue;
      CorNode*    vP       = corTreeLookup(aP, "value");
      const char* modified = str(aP, "modifiedAt");
      const char* observed = str(aP, "observedAt");
      if ((vP != NULL) && (vP->type == CorString) && (strcmp(vP->value.s, "uninitialized") == 0))
        check(allocP, checksP, "attribute.value", 0, "%s is \"uninitialized\": not one sample since the broker started", aP->name);
      else if (vP != NULL)
        check(allocP, checksP, "attribute.value", 1, "%s has a value, last changed %s%s%s", aP->name, modified ? modified : "(no modifiedAt)", observed ? ", observed " : "", observed ? observed : "");
    }
  }

  corTreeChildAdd(outP, checksP);
  corTreeChildAdd(outP, chP);
  return shapeResult(allocP, outP, false);
}
