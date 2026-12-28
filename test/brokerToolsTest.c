//
// FILE            brokerToolsTest.c
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <time.h>                                // time, gmtime_r

#include "mocks.h"
#include "peer.h"



#define V1  "GET /ngsi-ld/v1"



// -----------------------------------------------------------------------------
//
// checkOf - a diagnosis' check: the ix-th of that name, as JSON ("none": there is none)
//
static const char* checkOf(const char* answer, const char* what, int ix)
{
  static CorAlloc a;
  static bool     first = true;
  CorJson         json;

  if (first == true)
    corAllocBufferInit(&a, NULL, 0, 64 * 1024, NULL, "checkOf");
  first = false;
  corJsonCreate(&json, &a);

  CorNode* checksP = corTreeLookup(corJsonParse(&json, corAllocStrdup(&a, answer)), "checks");
  if (checksP == NULL)
    return answer;

  for (CorNode* cP = checksP->value.head; cP != NULL; cP = cP->next)
  {
    if ((strcmp(corTreeLookup(cP, "check")->value.s, what) == 0) && (ix-- == 0))
      return shapeRender(&a, cP) + strlen("{\"check\":\"\",") + strlen(what);
  }
  return "none";
}

#define CHECK_IS(answer, what, ix, okValue, detail)  COR_CHECK_STR(checkOf(answer, what, ix), "\"ok\":" okValue ",\"detail\":\"" detail "\"}")



COR_TEST(statusOfAQuietBroker)
{
  peerStart(false);
  peerAnswer("GET /admin/version", 200, "{\"coraine version\":\"0.12.0\"}");
  peerAnswer("GET /admin/health",  200, "{\"status\":\"ok\"}");
  peerAnswer("GET /admin/tenants", 200, "[\"a\"]");
  peerAnswer("GET /admin/plugins", 200, "{\"api\":[]}");
  peerAnswer("GET /admin/metrics", 200, "ngsild_requests_worker_total 3\nngsild_requests_inline_total 4\n");

  char expected[1024];
  snprintf(expected, sizeof(expected), "{\"broker\":\"%s\",\"version\":\"0.12.0\",\"health\":\"ok\",\"tenants\":[\"a\"],\"plugins\":{\"api\":[]},\"memory\":{},"
           "\"requests\":{\"total\":7},\"notifications\":{},\"countersSince\":\"the broker's start\",\"findings\":[{\"severity\":\"ok\",\"text\":\"nothing found that needs attention\"}]}", peerUrl);
  TOOL_OK("broker_status", "{}", expected);
}



COR_TEST(statusOfABrokerInTrouble)
{
  peerStart(false);
  peerAnswer("GET /admin/version", 200, "{}");
  peerAnswer("GET /admin/health",  200, "{\"status\":\"degraded\"}");
  peerAnswer("GET /admin/metrics", 200,
             "# HELP ngsild_memory_used_bytes x\n\n"
             "ngsild_memory_used_bytes 96\nngsild_memory_budget_bytes 100\nngsild_memory_resident_bytes 200\n"
             "ngsild_errors_4xx_total{path=\"/a/{id}\"} 1\nngsild_errors_4xx_total{path=\"/b \\\"c}\"} 2 1700000000\nngsild_errors_5xx_total 2\n"
             "ngsild_requests_refused_memory_total 5\nngsild_requests_refused_store_paused_total 6\nngsild_store_paused 1\n"
             "ngsild_request_latency_seconds_sum 0.5\nngsild_request_latency_seconds_count 100\n"
             "ngsild_notifications_sent_total 7\nngsild_notifications_failed_total 3\n"
             "ngsild_distop_forwarded_total 9\nngsild_distop_forward_failed_total 1\nngsild_sse_streams 2");
  const char* answer = tool("broker_status", "{}");
  COR_CHECK_INT(toolFailed, false);
  HAS(answer, "\"version\":\"unknown\",\"health\":\"degraded\",\"memory\":{\"usedBytes\":96,\"budgetBytes\":100,\"residentBytes\":200,\"usedPercent\":96},"
              "\"requests\":{\"total\":0,\"errors4xx\":3,\"errors5xx\":2,\"refusedMemory\":5,\"refusedStorePaused\":6,\"latencyAvgMs\":5},"
              "\"notifications\":{\"sent\":7,\"failed\":3},\"forwarding\":{\"forwarded\":9,\"failed\":1},\"sseStreams\":2,");
  HAS(answer, "{\"severity\":\"problem\",\"text\":\"health is 'degraded', not ok\"}");
  HAS(answer, "{\"severity\":\"problem\",\"text\":\"memory is at 96 % of its budget - requests are refused when it is full\"}");
  HAS(answer, "{\"severity\":\"problem\",\"text\":\"2 requests failed with a 5xx (a broker-side error) since it started\"}");
  HAS(answer, "{\"severity\":\"problem\",\"text\":\"5 requests were refused for lack of memory\"}");
  HAS(answer, "{\"severity\":\"problem\",\"text\":\"the store is paused - writes are refused until it is resumed\"}");
  HAS(answer, "{\"severity\":\"warning\",\"text\":\"3 of 10 notifications failed - diagnose_subscription says which subscription\"}");
  HAS(answer, "{\"severity\":\"warning\",\"text\":\"1 forwards to context sources (registrations) failed\"}");

  peerAnswerV[1].body = "{}";
  peerAnswerV[2].body = "ngsild_memory_used_bytes 85\nngsild_memory_budget_bytes 100\nngsild_distop_forwarded_total 9\nngsild_distop_forward_failed_total 0\n";
  answer = tool("broker_status", "{}");
  HAS(answer, "\"health\":\"unknown\"");
  HAS(answer, "\"findings\":[{\"severity\":\"warning\",\"text\":\"memory is at 85 % of its budget - requests are refused when it is full\"}]");

  peerAnswerV[2].status = 403;
  HAS(tool("broker_status", "{}"), "{\"severity\":\"info\",\"text\":\"the metrics are not available: 403 - the user's access does not include the admin API\"}");
}



COR_TEST(statusWithoutTheAdminApi)
{
  const char* why[][2] = { { "", "404 - no such admin resource (not a coraine broker, or a plugin not loaded)" }, { "401", "401 - the user's token is not accepted for the admin API" },
                           { "403", "403 - the user's access does not include the admin API" }, { "500", "an error from the broker" } };
  peerStart(false);
  for (int ix = 0; ix < 4; ix++)
  {
    char expected[512];

    peerAnswers = 0;
    if (ix > 0)
      peerAnswer("GET /admin/version", atoi(why[ix][0]), "");
    snprintf(expected, sizeof(expected), "\"findings\":[{\"severity\":\"warning\",\"text\":\"the admin API is not available: %s - only the NGSI-LD API can be read\"}]", why[ix][1]);
    HAS(tool("broker_status", "{}"), expected);
    COR_CHECK_INT(toolFailed, false);
  }
}



COR_TEST(config)
{
  peerStart(false);
  peerAnswer("GET /admin/config", 200,
             "{\"options\":[{\"name\":\"--port\",\"value\":1026,\"from\":\"default\"},{\"name\":\"--auth\",\"value\":\"oidc\",\"from\":\"env\",\"description\":\"The auth plugin\"},"
             "{\"name\":\"--dbPwd\",\"value\":\"s3cr\",\"from\":\"env\"},{\"name\":\"--apiKey\",\"value\":\"s3cr\",\"from\":\"file\",\"secret\":true},"
             "{\"name\":\"--authToken\",\"value\":\"s3cr\",\"from\":\"file\"},{\"name\":\"--dbURI\",\"value\":\"mongodb://u:s3cr@h\",\"from\":\"file\"},"
             "{\"name\":\"--tokenCache\",\"value\":true,\"from\":\"file\"},{\"name\":\"--userSecret\",\"value\":null,\"from\":\"file\"},{\"value\":7},8]}");

  const char* answer = tool("broker_config", "{}");
  COR_CHECK_INT(toolFailed, false);
  COR_CHECK(strstr(answer, "s3cr") == NULL);     // no secret, whatever the option's name
  COR_CHECK(strstr(answer, "--port") == NULL);
  HAS(answer, "{\"options\":10,\"shown\":\"the ones not at their default (from: command line, environment, file) - all: true for every option\",\"list\":["
              "{\"name\":\"--auth\",\"value\":\"oidc\",\"from\":\"env\",\"description\":\"The auth plugin\"},{\"name\":\"--dbPwd\",\"from\":\"env\",\"value\":\"(set - not shown)\"}");
  HAS(answer, "{\"name\":\"--tokenCache\",\"value\":true,\"from\":\"file\"},{\"name\":\"--userSecret\",\"value\":null,\"from\":\"file\"}]");

  HAS(tool("broker_config", "{\"all\":true}"), "\"shown\":\"all\",\"list\":[{\"name\":\"--port\",\"value\":1026,\"from\":\"default\"},");
  TOOL_OK("broker_config", "{\"match\":\"PLUGIN\"}",
          "{\"options\":10,\"shown\":\"the options whose name or description has the text asked for\",\"list\":[{\"name\":\"--auth\",\"value\":\"oidc\",\"from\":\"env\",\"description\":\"The auth plugin\"}]}");
  HAS(tool("broker_config", "{\"match\":\"port\"}"), "\"list\":[{\"name\":\"--port\"");

  peerAnswerV[0].body = "{}";
  TOOL_ERROR("broker_config", "{}", "the broker's /admin/config has no 'options' array");
  TOOL_ERROR("security_review", "{}", "the broker's /admin/config has no 'options' array");
  peerAnswerV[0].body = "no";
  TOOL_ERROR("broker_config", "{}", "the configuration is not available: the broker's answer is not JSON");
  peerAnswerV[0].status = 403;
  TOOL_ERROR("broker_config", "{}", "the configuration is not available: 403 - the user's access does not include the admin API");
  TOOL_ERROR("security_review", "{}", "the configuration is not available: 403 - the user's access does not include the admin API");
}



COR_TEST(metrics)
{
  peerStart(false);
  peerAnswer("GET /admin/metrics", 200, "# x\na_total{l=\"1\"} 1\na_total{l=\"2\"} 2.5\nb_bucket{le=\"1\"} 9\nb_size 4\nc_size NaN\nd_size\ne_size +Inf\n");
  HAS(tool("broker_metrics", "{}"), "\"metrics\":{\"a_total\":3.5,\"b_size\":4,\"c_size\":null,\"d_size\":0,\"e_size\":null}}");
  HAS(tool("broker_metrics", "{\"match\":\"size\"}"), "\"metrics\":{\"b_size\":4,");
  HAS(tool("broker_metrics", "{\"match\":\"zzz\"}"), "\"metrics\":{},\"note\":\"no metric has that in its name");

  peerAnswerV[0].body = "";
  TOOL_ERROR("broker_metrics", "{}", "the metrics are not available: the broker's answer is empty");
  peerAnswerV[0].status = 401;
  TOOL_ERROR("broker_metrics", "{}", "the metrics are not available: 401 - the user's token is not accepted for the admin API");
}



//
// A name longer than the table keeps, a label with no end (its line is passed over), more names than it holds
//
COR_TEST(oddMetrics)
{
  char* text = malloc(20000);
  char  name[121];

  memset(name, 'n', 120);
  name[120] = 0;
  peerStart(false);
  snprintf(text, 20000, "%s 7\nz 1\n", name);
  peerAnswer("GET /admin/metrics", 200, text);
  name[95] = 0;
  char expected[256];
  snprintf(expected, sizeof(expected), "\"metrics\":{\"%s\":7,\"z\":1}", name);
  HAS(tool("broker_metrics", "{}"), expected);

  peerAnswerV[0].body = "a 1\nb{l=\"x\nc 3\n";
  HAS(tool("broker_metrics", "{}"), "\"metrics\":{\"a\":1,\"c\":3}");

  peerAnswerV[0].body = "ngsild_memory_used_bytes NaN\nngsild_memory_budget_bytes 100\nngsild_errors_4xx_total +Inf\n";
  peerAnswer("GET /admin/version", 200, "{}");
  HAS(tool("broker_status", "{}"), "\"errors4xx\":9223372036854775807");

  text[0] = 0;
  for (int ix = 0; ix < 300; ix++)
    sprintf(text + strlen(text), "m%d 1\n", ix);
  strcat(text, "m0 5\n");
  peerAnswerV[0].body = text;
  const char* answer = tool("broker_metrics", "{}");
  HAS(answer, "\"m0\":6,");
  HAS(answer, "\"m255\":1}");
  free(text);
}



COR_TEST(indexes)
{
  peerStart(false);
  peerAnswer("GET /admin/indexes",     200, "[\"speed\"]");
  TOOL_OK("list_indexes", "{}", "{\"indexes\":[\"speed\"],\"historyIndexes\":\"none - no history (TRoE) database, or not readable\"}");
  peerAnswer("GET /admin/troeIndexes", 200, "[]");
  TOOL_OK("list_indexes", "{}", "{\"indexes\":[\"speed\"],\"historyIndexes\":[]}");
  peerAnswerV[0].status = 403;
  TOOL_OK("list_indexes", "{}", "{\"indexes\":\"403 - the user's access does not include the admin API\",\"historyIndexes\":[]}");
}



COR_TEST(inventory)
{
  peerStart(false);
  peerAnswer("GET /admin/bridges/mqtt%2F1/inventory", 200, "{\"devices\":[]}");
  TOOL_OK("bridge_inventory", "{\"bridge\":\"mqtt/1\"}", "{\"devices\":[]}");
  TOOL_ERROR("bridge_inventory", "{\"bridge\":\"x\"}", "no bridge 'x' in this broker - broker_status lists the plugins loaded");
  HAS(tool("bridge_inventory", "{}"), "'bridge' is required");
  HAS(tool("bridge_inventory", "{\"bridge\":\"\"}"), "'bridge' is required");
  peerAnswerV[0].body = "[\"d1\"]";              // a tool's result is an object
  TOOL_OK("bridge_inventory", "{\"bridge\":\"mqtt/1\"}", "{\"inventory\":[\"d1\"]}");
  peerAnswerV[0].status = 500;
  COR_CHECK_STR(tool("bridge_inventory", "{\"bridge\":\"mqtt/1\"}"), "{\"status\":500,\"body\":\"[\\\"d1\\\"]\"}");
}



COR_TEST(readsTheLog)
{
  peerStart(false);
  peerAnswer("GET /admin/log/lines?lines=50", 200, "{\"matched\":3,\"lines\":[1,2]}");
  peerAnswer("GET /admin/log/lines?lines=2&types=EW&match=a%20b%3A&since=2026-11-20T12:00:00Z", 200, "{\"matched\":2,\"lines\":[1,2]}");
  peerAnswer("GET /admin/log/lines?lines=500", 200, "{}");
  peerAnswer("GET /admin/log/lines?lines=1", 200, "[]");
  HAS(tool("read_log", "{}"), "{\"matched\":3,\"lines\":[1,2],\"note\":\"the newest of the lines that match");
  HAS(tool("read_log", "{\"lines\":2,\"types\":\"EW\",\"match\":\"a b:\",\"since\":\"2026-11-20T12:00:00Z\"}"), "{\"matched\":2,\"lines\":[1,2],\"note\":\"oldest first;");
  HAS(tool("read_log", "{\"lines\":100000000000,\"types\":\"\",\"match\":\"\",\"since\":\"\"}"), "{\"note\":\"oldest first;");
  COR_CHECK_INT(toolFailed, false);
  TOOL_ERROR("read_log", "{\"lines\":-4.5}", "the log is not available: the broker's answer is not a JSON object");

  const char* errors[][2] = { { "404", "COR_FEATURE_LOG_LINES (404)" }, { "405", "COR_FEATURE_LOG_LINES (405)" }, { "501", "COR_FEATURE_LOG_LINES (501)" },
                              { "409", "it runs with --logLines 0" }, { "400", "the broker refused the parameters: []" }, { "403", "the log is not available: 403" } };
  for (int ix = 0; ix < 6; ix++)
  {
    peerAnswerV[3].status = atoi(errors[ix][0]);
    HAS(tool("read_log", "{\"lines\":0}"), errors[ix][1]);
    COR_CHECK(toolFailed);
  }
  peerAnswerV[3].status = 400;
  peerAnswerV[3].body   = "";
  TOOL_ERROR("read_log", "{\"lines\":1}", "the broker refused the parameters: 400");
}



// -----------------------------------------------------------------------------
//
// config1 - /admin/config with these options
//
static const char* review(const char* options)
{
  static char body[4096];

  snprintf(body, sizeof(body), "{\"options\":[{\"x\":1},%s]}", options);
  peerAnswers = 0;
  peerAnswer("GET /admin/config", 200, body);
  const char* answer = tool("security_review", "{}");
  COR_CHECK_INT(toolFailed, false);
  HAS(answer, "\"notChecked\":\"the network around the broker");
  return answer;
}

#define O(name, value)   "{\"name\":\"" name "\",\"value\":" value ",\"from\":\"default\"}"

COR_TEST(securityWide)
{
  peerStart(false);
  const char* answer = review(O("--port", "1027") "," O("--apiPlugins", "\"admin,v2\"") "," O("--corsOrigin", "\"__ALL\"") "," O("--insecureNotif", "true") "," O("--policyApiPort", "9") ","
                              O("--policyApiHost", "\"0.0.0.0\"") "," O("--corPort", "2026") "," O("--healthPort", "81") "," O("--transports", "\"ws\"") "," O("--dbHost", "\"db1\"") ","
                              O("--troe", "\"timescale\"") "," O("--troeHost", "\"pg1\"") ",{\"name\":\"--dbPwd\",\"value\":\"***\",\"from\":\"longOption\"}");
  HAS(answer, "{\"summary\":\"not safe to expose: see the high findings\",\"findings\":[{\"severity\":\"high\",\"text\":\"No auth plugin (--auth): whoever reaches port 1027 can");
  HAS(answer, "and use the admin API");
  HAS(answer, "{\"severity\":\"info\",\"text\":\"No HTTPS (--https): requests and answers cross");
  HAS(answer, "{\"severity\":\"high\",\"text\":\"CORS for any origin (--corsOrigin __ALL) with no auth");
  HAS(answer, "{\"severity\":\"medium\",\"text\":\"--insecureNotif:");
  HAS(answer, "{\"severity\":\"high\",\"text\":\"The policy API (the ODRL policies fdsc.so decides with) on port 9, listening on 0.0.0.0: whoever reaches it");
  HAS(answer, "{\"severity\":\"high\",\"text\":\"cor:// on port 2026, every address (IPv4 and IPv6) - the same API as HTTP, with no auth either\"}");
  HAS(answer, "{\"severity\":\"info\",\"text\":\"The health port 81 is outside");
  HAS(answer, "{\"severity\":\"medium\",\"text\":\"Transports ws: the API over WebSocket - each message carries its own Authorization; with no auth, none is checked\"}");
  HAS(answer, "{\"severity\":\"high\",\"text\":\"MongoDB at db1 without credentials");
  HAS(answer, "{\"severity\":\"medium\",\"text\":\"TimescaleDB at pg1 with no --troeUser");
  HAS(answer, "{\"severity\":\"medium\",\"text\":\"A database password on the command line");
}

COR_TEST(securityGood)
{
  peerStart(false);
  const char* answer = review(O("--auth", "\"oidc\"") "," O("--https", "true") "," O("--corsOrigin", "\"https://a\"") "," O("--policyApiPort", "9") "," O("--corPort", "2026") ","
                              O("--policyApiHost", "\"localhost\"") "," O("--transports", "\"ws\"") "," O("--dbHost", "\"db1\"") "," O("--dbUser", "\"u\"") ",{\"name\":\"--dbPwd\",\"value\":\"***\",\"from\":\"env\"}");
  HAS(answer, "{\"summary\":\"no high finding\",\"findings\":[{\"severity\":\"ok\",\"text\":\"Auth plugin oidc: every request is asked");
  HAS(answer, "{\"severity\":\"ok\",\"text\":\"HTTPS on the NGSI-LD port (--https)\"}");
  HAS(answer, "{\"severity\":\"ok\",\"text\":\"The policy API (the ODRL policies fdsc.so decides with) on port 9, listening on localhost - this machine only\"}");
  HAS(answer, "{\"severity\":\"info\",\"text\":\"cor:// on port 2026, every address (IPv4 and IPv6) - the same API as HTTP, asked of the auth plugin as HTTP is\"}");
  HAS(answer, "Authorization, checked as a request\"}");
  COR_CHECK(strstr(answer, "MongoDB") == NULL);
  COR_CHECK(strstr(answer, "password") == NULL);
}

COR_TEST(securityMixed)
{
  peerStart(false);
  const char* answer = review(O("--auth", "\"oidc\"") "," O("--https", "false") "," O("--corsOrigin", "\"__ALL\"") "," O("--dbHost", "\"localhost\"") "," O("--port", "0") "," O("--corPort", "1.5") ","
                              "{\"name\":\"--transports\"},{\"name\":\"--troePwd\",\"value\":\"***\",\"from\":\"shortOption\"},{\"name\":\"--troe\",\"value\":\"timescale\"}");
  HAS(answer, "\"summary\":\"no high finding\"");
  HAS(answer, "{\"severity\":\"medium\",\"text\":\"No HTTPS (--https): the clients' tokens cross");
  HAS(answer, "{\"severity\":\"medium\",\"text\":\"CORS for any origin (--corsOrigin __ALL): any web page");
  HAS(answer, "{\"severity\":\"medium\",\"text\":\"MongoDB at localhost without credentials (--dbUser, --dbURI): whoever reaches it reads and writes the data directly, around the broker and its auth - on this machine; keep MongoDB bound to localhost\"}");
  HAS(answer, "TimescaleDB at localhost with no");
  HAS(answer, "A database password on the command line");

  HAS(review(O("--dbHost", "\"\"") "," O("--policyApiPort", "9")), "whoever reaches port 1026 can");
  HAS(review(O("--dbHost", "\"\"")), "MongoDB at localhost without");
  HAS(review(O("--dbURI", "\"***\"")), "\"summary\":\"not safe to expose");
}



// -----------------------------------------------------------------------------
//
// diagnose_subscription
//
#define SUB(members)  "{\"id\":\"urn:S\",\"type\":\"Subscription\"" members "}"
#define ENDPOINT(uri) ",\"notification\":{\"endpoint\":{\"uri\":\"" uri "\"}}"
#define S1            V1 "/subscriptions/urn:S?options=sysAttrs"
#define DIAGNOSE      "diagnose_subscription", "{\"id\":\"urn:S\"}"
#define DIAGNOSE_E    "diagnose_subscription", "{\"id\":\"urn:S\",\"entityId\":\"urn:E1\"}"

static void subscription(const char* body)
{
  if (peerFd == -1)
    peerStart(false);
  peerAnswers = 0;
  peerAnswer(S1, 200, body);
}

static void counted(const char* query, const char* count)
{
  static char textV[32][512];                    // the peer keeps the pointers
  static int  texts   = 0;
  char*       request = textV[texts++];
  char*       header  = textV[texts++];

  sprintf(request, V1 "/entities?count=true&limit=0%s", query);
  sprintf(header, "NGSILD-Results-Count: %s\r\n", count);
  peerAnswerH(request, 200, header, "[]");
}



COR_TEST(subscriptionErrors)
{
  HAS(tool("diagnose_subscription", "{}"), "'id' is required");
  HAS(tool("diagnose_subscription", "{\"id\":\"\"}"), "'id' is required");
  subscription("[]");
  TOOL_ERROR("diagnose_subscription", "{\"id\":\"urn:X\"}", "no subscription 'urn:X' in this tenant - list_subscriptions shows the ones there are");
  tool(DIAGNOSE);
  COR_CHECK(toolFailed);
  peerAnswerV[0].status = 500;
  COR_CHECK_STR(tool(DIAGNOSE), "{\"status\":500,\"body\":\"[]\"}");
}



COR_TEST(subscriptionState)
{
  subscription(SUB(",\"status\":\"active\",\"isActive\":true,\"expiresAt\":\"2999-01-01T00:00:00Z\"" ENDPOINT("http://10.0.0.7/n")));
  const char* answer = tool(DIAGNOSE);
  COR_CHECK_INT(toolFailed, false);
  HAS(answer, "{\"subscription\":\"urn:S\",\"definition\":{\"id\":\"urn:S\",");
  HAS(answer, "\"summary\":\"no check failed - ");
  CHECK_IS(answer, "status",    0, "true", "active");
  CHECK_IS(answer, "expiresAt", 0, "true", "2999-01-01T00:00:00Z - not yet");
  CHECK_IS(answer, "endpoint",  0, "null", "http://10.0.0.7/n - the broker must be able to reach it (network, firewall, TLS)");
  CHECK_IS(answer, "delivery",  0, "null", "the broker shows no notification attempt for it yet (its statistics are written every few seconds)");

  subscription(SUB(",\"status\":\"paused\",\"expiresAt\":\"2020-01-01T00:00:00Z\"" ENDPOINT("http://localhost:9/n")));
  answer = tool(DIAGNOSE);
  HAS(answer, "\"summary\":\"the checks with ok false are why - the first one first\"");
  CHECK_IS(answer, "status",    0, "false", "paused - a subscription notifies only while active (isActive true, status active)");
  CHECK_IS(answer, "expiresAt", 0, "false", "2020-01-01T00:00:00Z - expired: it no longer notifies");
  CHECK_IS(answer, "endpoint",  0, "null", "http://localhost:9/n - 'localhost' is the broker's own machine: the receiver must run there, not on the user's");

  subscription(SUB(",\"isActive\":false" ENDPOINT("https://a.example.org/n")));
  answer = tool(DIAGNOSE);
  CHECK_IS(answer, "status",    0, "false", "(no status) - a subscription notifies only while active (isActive true, status active)");
  CHECK_IS(answer, "endpoint",  0, "false", "https://a.example.org/n - a placeholder domain: no receiver is there");
}



//
// A subscription without a notification, and one whose notification is no object
//
COR_TEST(subscriptionWithoutNotification)
{
  subscription(SUB(""));
  const char* answer = tool(DIAGNOSE);
  CHECK_IS(answer, "endpoint", 0, "false", "no notification.endpoint.uri");
  subscription(SUB(",\"notification\":\"x\""));
  CHECK_IS(tool(DIAGNOSE), "endpoint", 0, "false", "no notification.endpoint.uri");
  subscription(SUB(",\"notification\":{}"));
  CHECK_IS(tool(DIAGNOSE), "endpoint", 0, "false", "no notification.endpoint.uri");
}



COR_TEST(subscriptionDelivery)
{
  subscription(SUB(",\"notification\":{\"timesSent\":7,\"timesFailed\":2.0,\"lastNotification\":\"T3\",\"lastFailure\":\"T3\",\"lastSuccess\":\"T2\",\"status\":\"failed\",\"lastErrorReason\":\"refused\"}"));
  const char* answer = tool(DIAGNOSE);
  CHECK_IS(answer, "delivery", 0, "false", "timesSent 7, timesFailed 2, lastNotification T3, lastSuccess T2, lastFailure T3, status failed - failing now");
  CHECK_IS(answer, "lastErrorReason", 0, "false", "refused");

  subscription(SUB(",\"notification\":{\"lastFailure\":\"T3\",\"timesFailed\":\"x\"}"));
  CHECK_IS(tool(DIAGNOSE), "delivery", 0, "false", "timesSent 0, timesFailed 0, lastNotification -, lastSuccess -, lastFailure T3 - failing now: the receiver did not take the last one");

  subscription(SUB(",\"notification\":{\"timesSent\":1,\"lastSuccess\":\"T3\",\"lastFailure\":\"T2\"}"));
  CHECK_IS(tool(DIAGNOSE), "delivery", 0, "true", "timesSent 1, timesFailed 0, lastNotification -, lastSuccess T3, lastFailure T2");
}



COR_TEST(subscriptionMatches)
{
  subscription(SUB(",\"entities\":[{\"type\":\"Store\"},{\"type\":\"Shop\",\"id\":\"urn:1\"},{\"type\":\"Mall\",\"idPattern\":\"urn:.*\"}],\"q\":\"a>1\",\"scopeQ\":\"/A\","
                   "\"watchedAttributes\":[\"stock\",\"nme\",7],\"geoQ\":{\"georel\":\"within\",\"geometry\":\"Point\",\"coordinates\":[1,2],\"geoproperty\":\"site\"}" ENDPOINT("x")));
  counted("&type=Store", "2");
  counted("&type=Shop&id=urn:1", "1");
  counted("&type=Mall&idPattern=urn%3A.%2A", "0");
  counted("&type=Store,Shop,Mall&q=a%3E1&scopeQ=%2FA&georel=within&geometry=Point&coordinates=%5B1%2C2%5D&geoproperty=site", "0");
  counted("&type=Store,Shop,Mall&q=stock", "3");
  counted("&type=Store,Shop,Mall&q=nme", "0");
  const char* answer = tool(DIAGNOSE);
  CHECK_IS(answer, "entities", 0, "true",  "type Store: 2 entities now");
  CHECK_IS(answer, "entities", 1, "true",  "type Shop, id urn:1: 1 entity now");
  CHECK_IS(answer, "entities", 2, "false", "type Mall, idPattern urn:.*: 0 entities now - nothing of that kind exists: check the type name (and the @context it was created with)");
  CHECK_IS(answer, "filters",  0, "null",  "q a>1 scopeQ /A geoQ: 0 entities match now - none: a notification comes only once an entity changes so that it matches");
  CHECK_IS(answer, "watchedAttribute", 0, "true",  "stock: 3 entities of the types have it");
  CHECK_IS(answer, "watchedAttribute", 1, "false", "nme: 0 entities of the types have it - none has it: the name may be wrong, or expanded with another @context than the data's");
  COR_CHECK_STR(checkOf(answer, "watchedAttribute", 2), "none");

  subscription(SUB(",\"entities\":[{\"type\":\"Store\"}],\"geoQ\":{\"georel\":\"within\",\"geometry\":\"Point\",\"coordinates\":\"[1,2]\"}"));
  counted("&type=Store&georel=within&geometry=Point&coordinates=%5B1%2C2%5D", "1");
  CHECK_IS(tool(DIAGNOSE), "filters", 0, "true", " geoQ: 1 entity match now - a notification comes when one of them changes (per its triggers)");

  subscription(SUB(",\"q\":\"a\",\"geoQ\":{}"));      // no entities, an empty geoQ
  counted("&q=a", "1");
  answer = tool(DIAGNOSE);
  CHECK_IS(answer, "filters", 0, "true", "q a geoQ: 1 entity match now - a notification comes when one of them changes (per its triggers)");
  COR_CHECK_STR(checkOf(answer, "entities", 0), "none");
}



//
// The broker refuses a count: how many match is not known - not zero
//
COR_TEST(notCounted)
{
  subscription(SUB(",\"entities\":[{\"type\":\"Store\"}],\"q\":\"a>>\",\"watchedAttributes\":[\"stock\"]"));
  peerAnswer(V1 "/entities?*", 400, "{\"title\":\"bad\"}");
  const char* answer = tool(DIAGNOSE);
  CHECK_IS(answer, "entities",         0, "null", "type Store: the broker did not count them");
  CHECK_IS(answer, "filters",          0, "null", "q a>>: the broker did not count the entities that match");
  CHECK_IS(answer, "watchedAttribute", 0, "null", "stock: the broker did not count the entities that have it");
}



//
// An EntitySelector's id may be an array (TS 104-175, 5.2.6.6.3), and it is stronger than the idPattern
//
COR_TEST(manyIds)
{
  subscription(SUB(",\"entities\":[{\"type\":\"Store\",\"id\":[\"urn:E1\",7,\"urn:E2\"],\"idPattern\":\"^nope\"}]"));
  counted("&type=Store&id=urn:E1,urn:E2", "2");
  peerAnswer(V1 "/entities/urn:E1?options=sysAttrs", 200, "{\"id\":\"urn:E1\",\"type\":\"Store\"}");
  peerAnswer(V1 "/entities/urn:E3?options=sysAttrs", 200, "{\"id\":\"urn:E3\",\"type\":\"Store\"}");
  const char* answer = tool(DIAGNOSE_E);
  CHECK_IS(answer, "entities", 0, "true", "type Store, id urn:E1,urn:E2: 2 entities now");
  CHECK_IS(answer, "entity.selected", 0, "true", "urn:E1 (type Store) is one of the entities it watches");
  CHECK_IS(tool("diagnose_subscription", "{\"id\":\"urn:S\",\"entityId\":\"urn:E3\"}"), "entity.selected", 0, "false",
           "urn:E3 (type Store) is not: its type or id is not in the subscription's 'entities'");
}



COR_TEST(subscriptionTiming)
{
  subscription(SUB(",\"notificationTrigger\":[\"attributeUpdated\",3,\"entityUpdated\"],\"timeInterval\":60,\"throttling\":5.0,\"jsonldContext\":\"http://c/1\""));
  const char* answer = tool(DIAGNOSE);
  CHECK_IS(answer, "notificationTrigger", 0, "null", "attributeUpdated, entityUpdated - not on creation: a new entity does not notify until it is updated");
  CHECK_IS(answer, "timeInterval", 0, "null", "every 60 s - periodic: it notifies on time, not on change");
  CHECK_IS(answer, "throttling",   0, "null", "at most one notification every 5 s - changes in between are not notified on their own");
  COR_CHECK_STR(checkOf(answer, "@context", 0), "none");

  mcpSession.context = "http://c/2";
  CHECK_IS(tool(DIAGNOSE), "@context", 0, "null", "the subscription was made with http://c/1, this session reads with http://c/2 - its type and attribute names expand with its own");
  mcpSession.context = "http://c/1";
  COR_CHECK_STR(checkOf(tool(DIAGNOSE), "@context", 0), "none");

  subscription(SUB(",\"notificationTrigger\":[\"entityCreated\"]"));
  CHECK_IS(tool(DIAGNOSE), "notificationTrigger", 0, "null", "entityCreated");
  subscription(SUB(",\"notificationTrigger\":[\"attributeCreated\"]"));
  CHECK_IS(tool(DIAGNOSE), "notificationTrigger", 0, "null", "attributeCreated");
}



//
// An endpoint's uri longer than a check's text can be: cut, between two characters
//
COR_TEST(aLongUri)
{
  char* body = malloc(4000);
  int   len  = sprintf(body, "{\"notification\":{\"endpoint\":{\"uri\":\"http://a/");

  for (int ix = 0; ix < 1000; ix++)
    len += sprintf(body + len, "%s", "€");
  strcpy(body + len, "\"}}}");
  subscription(body);
  HAS(checkOf(tool(DIAGNOSE), "endpoint", 0), "\"ok\":null,\"detail\":\"http://a/€€");
}



//
// 120 watched attributes: the definition shows 100 and a marker; every one is checked, and the marker is no attribute
//
COR_TEST(manyWatched)
{
  char* body = malloc(8000);
  char* p    = body + sprintf(body, "{\"entities\":[{\"type\":\"Store\"}],\"watchedAttributes\":[\"a0\"");

  for (int ix = 1; ix < 120; ix++)
    p += sprintf(p, ",\"a%d\"", ix);
  strcpy(p, "]}");
  subscription(body);
  peerAnswerH(V1 "/entities?*", 200, "NGSILD-Results-Count: 1\r\n", "[]");
  const char* answer = tool(DIAGNOSE);
  HAS(answer, "\"a99\",\"…[+20 items cut]\"]}");
  CHECK_IS(answer, "watchedAttribute", 119, "true", "a119: 1 entity of the types have it");
  COR_CHECK_STR(checkOf(answer, "watchedAttribute", 120), "none");
}



COR_TEST(anEntity)
{
  subscription(SUB(",\"createdAt\":\"2026-06-01T00:00:00Z\",\"entities\":[{\"type\":\"Shop\"},{\"type\":\"Store\",\"idPattern\":\"[\"},{\"type\":\"Store\",\"id\":\"urn:E2\"},{\"type\":\"Store\",\"idPattern\":\"E9$\"},"
                   "{\"type\":\"Store\",\"idPattern\":\"E1$\"}],\"q\":\"a\",\"watchedAttributes\":[\"none\",\"old\",\"new\",\"plain\",9]"));
  peerAnswer(V1 "/entities/urn:E1?options=sysAttrs", 200,
             "{\"id\":\"urn:E1\",\"type\":\"Store\",\"old\":{\"modifiedAt\":\"2026-05-01T00:00:00Z\"},\"new\":{\"modifiedAt\":\"2026-07-01T00:00:00Z\"},\"plain\":{\"value\":1}}");
  counted("&type=Store&id=urn:E1&q=a", "1");
  const char* answer = tool(DIAGNOSE_E);
  CHECK_IS(answer, "entity.selected", 0, "true", "urn:E1 (type Store) is one of the entities it watches");
  CHECK_IS(answer, "entity.filters",  0, "true", "it matches the subscription's q / scopeQ / geoQ now");
  CHECK_IS(answer, "entity.watchedAttribute", 0, "false", "none: the entity does not have it");
  CHECK_IS(answer, "entity.watchedAttribute", 1, "false", "old: last changed 2026-05-01T00:00:00Z, the subscription made 2026-06-01T00:00:00Z - before the subscription existed: it has not changed since, so nothing was notified");
  CHECK_IS(answer, "entity.watchedAttribute", 2, "true",  "new: last changed 2026-07-01T00:00:00Z, the subscription made 2026-06-01T00:00:00Z - after: that change should have notified");
  CHECK_IS(answer, "entity.watchedAttribute", 3, "true",  "plain: present (no modifiedAt to compare)");

  --peerAnswers;
  counted("&type=Store&id=urn:E1&q=a", "0");
  CHECK_IS(tool(DIAGNOSE_E), "entity.filters", 0, "false", "it does not match the subscription's q / scopeQ / geoQ now - no notification while it does not");
  --peerAnswers;
  CHECK_IS(tool(DIAGNOSE_E), "entity.filters", 0, "null", "the broker did not say whether it matches the subscription's q / scopeQ / geoQ");

  subscription(SUB(",\"entities\":[{\"type\":\"Shop\"}],\"watchedAttributes\":[\"a\"]"));
  CHECK_IS(tool(DIAGNOSE_E), "entity", 0, "false", "urn:E1: not in this tenant");
  peerAnswer(V1 "/entities/urn:E1?options=sysAttrs", 200, "{\"id\":\"urn:E1\",\"a\":{\"modifiedAt\":\"T\"}}");
  answer = tool(DIAGNOSE_E);
  CHECK_IS(answer, "entity.selected", 0, "false", "urn:E1 (type ?) is not: its type or id is not in the subscription's 'entities'");
  CHECK_IS(answer, "entity.watchedAttribute", 0, "true", "a: present");
  peerAnswerV[1].status = 403;
  CHECK_IS(tool(DIAGNOSE_E), "entity", 0, "false", "urn:E1: not readable");
}



//
// What a subscription's 'type' may be: a type selection (TS 104-175, 7.2.2), or "*"; an entity may have several types
//
COR_TEST(typesOfAnEntity)
{
  const char* yes = "\"ok\":true,\"detail\":\"urn:E1 (type Store) is one of the entities it watches\"}";

  subscription(SUB(",\"entities\":[{\"type\":\"*\"}]"));
  peerAnswer(V1 "/entities/urn:E1?options=sysAttrs", 200, "{\"id\":\"urn:E1\",\"type\":\"Store\"}");
  COR_CHECK_STR(checkOf(tool(DIAGNOSE_E), "entity.selected", 0), yes);

  peerAnswerV[0].body = SUB(",\"entities\":[{\"type\":\"Shop,Store\"}]");
  counted("&type=Shop,Store&id=urn:E1", "1");
  COR_CHECK_STR(checkOf(tool(DIAGNOSE_E), "entity.selected", 0), yes);
  peerAnswerV[0].body = SUB(",\"entities\":[{\"type\":\"(Shop;Store)\"}]");
  counted("&type=(Shop;Store)&id=urn:E1", "0");
  HAS(checkOf(tool(DIAGNOSE_E), "entity.selected", 0), "\"ok\":false");

  peerAnswerV[0].body = SUB(",\"entities\":[{\"type\":\"Store\"}]");
  peerAnswerV[1].body = "{\"id\":\"urn:E1\",\"type\":[\"Shop\",\"Store\"]}";
  CHECK_IS(tool(DIAGNOSE_E), "entity.selected", 0, "true", "urn:E1 (type Shop, Store) is one of the entities it watches");
}



//
// An attribute with several instances (datasetId): the last of their changes counts
//
COR_TEST(instancesOfAnAttribute)
{
  subscription(SUB(",\"createdAt\":\"T5\",\"entities\":[{\"type\":\"Store\"}],\"watchedAttributes\":[\"a\"]"));
  peerAnswer(V1 "/entities/urn:E1?options=sysAttrs", 200, "{\"id\":\"urn:E1\",\"type\":\"Store\",\"a\":[{\"modifiedAt\":\"T4\"},{\"modifiedAt\":\"T7\"},{\"modifiedAt\":\"T6\"},{}]}");
  CHECK_IS(tool(DIAGNOSE_E), "entity.watchedAttribute", 0, "true", "a: last changed T7, the subscription made T5 - after: that change should have notified");
}



// -----------------------------------------------------------------------------
//
// diagnose_device
//
#define CHANNEL(members)  "{\"id\":\"urn:C1\",\"entity\":{\"id\":\"urn:E1\"},\"entityAttribute\":\"level\",\"channelTarget\":\"tank/1\"" members "}"
#define DEVICE            "diagnose_device", "{\"entity\":\"urn:E1\",\"attribute\":\"level\"}"

static void device(const char* bridges, const char* channels, const char* entity)
{
  if (peerFd == -1)
    peerStart(false);
  peerAnswers = 0;
  peerAnswer(V1 "/bridges", 200, bridges);
  peerAnswer(V1 "/channels", 200, channels);
  peerAnswer(V1 "/entities/urn:E1?options=sysAttrs*", 200, entity);
}



COR_TEST(deviceThatWorks)
{
  device("[{\"id\":\"urn:B:mqtt\",\"status\":\"available\"},{}]",
         "[" CHANNEL(",\"status\":\"available\",\"samplesIn\":12,\"channelDirection\":\"in\",\"bridgeId\":\"urn:B:mqtt\"") ",{\"entity\":{\"id\":\"urn:E2\"}},{},"
         "{\"entity\":{\"id\":\"urn:E1\"},\"entityAttribute\":\"other\"}]",
         "{\"id\":\"urn:E1\",\"level\":{\"value\":3,\"modifiedAt\":\"T1\",\"observedAt\":\"T0\"},\"b\":{\"value\":3},\"r\":{\"object\":\"urn:x\"}}");
  peerAnswer("GET /admin/log/lines?lines=10&types=EW&match=mqtt", 200, "{\"lines\":[\"W x\"]}");
  const char* answer = tool(DEVICE);
  COR_CHECK_INT(toolFailed, false);
  HAS(answer, "{\"logErrors\":[\"W x\"],\"checks\":[");
  HAS(answer, "\"channels\":[{\"id\":\"urn:C1\",\"attribute\":\"level\",\"endpoint\":\"tank/1\",\"direction\":\"in\",\"status\":\"available\",\"samplesIn\":12}]}");
  CHECK_IS(answer, "channel.status",    0, "true", "urn:C1 (level <- tank/1): available");
  CHECK_IS(answer, "channel.samplesIn", 0, "true", "urn:C1: 12 samples in since the broker started");
  CHECK_IS(answer, "attribute.value",   0, "true", "level has a value, last changed T1, observed T0");
  CHECK_IS(answer, "attribute.value",   1, "true", "b has a value, last changed (no modifiedAt)");
  COR_CHECK_STR(checkOf(answer, "attribute.value", 2), "none");
  COR_CHECK_STR(checkOf(answer, "bridge", 0), "none");
}



COR_TEST(deviceThatDoesNot)
{
  device("[{\"id\":\"urn:B:mqtt\",\"status\":\"dormant\"},{\"status\":\"dormant\"}]",
         "[" CHANNEL(",\"status\":\"dormant\",\"statusReason\":\"no plugin\",\"samplesIn\":0,\"payloadsRefused\":3,\"bridgeId\":\"mqtt\"") ","
         CHANNEL(",\"channelDirection\":\"out\"") "," CHANNEL(",\"samplesIn\":0,\"endpointDiscovered\":true") ",{\"entity\":{\"id\":\"urn:E1\"},\"samplesIn\":0}]",
         "{\"level\":{\"value\":\"uninitialized\"}}");
  const char* answer = tool(DEVICE);
  CHECK_IS(answer, "bridge", 0, "false", "urn:B:mqtt is dormant - its plugin is not on --bridges, or it could not start; none of its Channels carries anything");
  CHECK_IS(answer, "bridge", 1, "false", "a bridge is dormant - its plugin is not on --bridges, or it could not start; none of its Channels carries anything");
  CHECK_IS(answer, "channel.status",    0, "false", "urn:C1 (level <- tank/1): dormant - no plugin");
  CHECK_IS(answer, "channel.status",    1, "false", "urn:C1 (level <- tank/1): ?");
  CHECK_IS(answer, "channel.samplesIn", 0, "false", "urn:C1: no sample has come in on tank/1 since the broker started - the device does not publish there: the topic or address, the device, the network");
  CHECK_IS(answer, "channel.samplesIn", 1, "false", "urn:C1: no sample has come in on tank/1 since the broker started (the endpoint was discovered: the device is there, and silent)");
  CHECK_IS(answer, "channel.samplesIn", 2, "false", ": no sample has come in on its endpoint since the broker started - the device does not publish there: the topic or address, the device, the network");
  CHECK_IS(answer, "channel.payloadsRefused", 0, "false", "urn:C1: 3 payloads refused by the payload check - they come in and are not stored (the value's type or range)");
  CHECK_IS(answer, "channel.direction", 0, "false", "urn:C1 carries the attribute OUT to the device only - nothing comes in on it");
  CHECK_IS(answer, "attribute.value",   0, "false", "level is \\\"uninitialized\\\": not one sample since the broker started");
  HAS(answer, "\"statusReason\":\"no plugin\"");
}



COR_TEST(deviceOfNoBridge)
{
  HAS(tool("diagnose_device", "{}"), "'entity' is required");
  HAS(tool("diagnose_device", "{\"entity\":\"\"}"), "'entity' is required");
  device("[]", "{}", "[]");
  peerAnswerV[2].status = 404;
  const char* answer = tool(DEVICE);
  HAS(checkOf(answer, "bridges", 0), "the broker has no Bridge");
  HAS(checkOf(answer, "channels", 0), "no Channel maps urn:E1 level - ");
  HAS(checkOf(answer, "entity", 0), "urn:E1: no such entity");
  HAS(checkOf(tool("diagnose_device", "{\"entity\":\"urn:E1\"}"), "channels", 0), "no Channel maps urn:E1 - ");
  peerAnswerV[2].status = 500;
  CHECK_IS(tool(DEVICE), "entity", 0, "false", "urn:E1: could not be read");

  peerAnswerV[2].status = 200;                   // an answer that is no entity
  peerAnswerV[2].body   = "\"text\"";
  CHECK_IS(tool(DEVICE), "entity", 0, "false", "urn:E1: could not be read");

  peerAnswerV[0].body = "{}";
  TOOL_ERROR("diagnose_device", "{\"entity\":\"urn:E1\"}", "this broker has no bridges API (GET /ngsi-ld/v1/bridges answered 200): not a coraine with bridges");
}



COR_TEST(deviceLogWithoutLines)
{
  device("[{}]", "[" CHANNEL(",\"bridgeId\":\"mqtt\"") "]", "{}");
  peerAnswer("GET /admin/log/lines*", 200, "[]");
  COR_CHECK(strstr(tool(DEVICE), "logErrors") == NULL);
}
