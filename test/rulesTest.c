//
// FILE            rulesTest.c
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include "mocks.h"
#include "peer.h"



#define RULES  "GET /ngsi-ld/v1/entities?type=Rule&options=keyValues&limit=1000"
#define NOTE   "\"note\":\"keyValues: when/then/else are the rule; fired, firedElse, firedAt, lastError (with observedAt) are corCep's statistics; enabled false: not run\"}"
#define ARGS   "{\"rules\":[{\"id\":\"r\"}],\"events\":[]}"



#if defined(__linux__)    // mocks
COR_TEST(theList)
{
  peerStart(false);
  peerAnswer(RULES, 200, "[{\"id\":\"urn:Rule:Night\"},{\"name\":\"Day pump\"},{\"id\":7},3]");
  mcpSession.tenant      = "plant";
  mcpSession.rulesTenant = "rules";

  TOOL_OK("list_rules", "{}", "{\"rules\":4,\"tenant\":\"rules\",\"list\":[{\"id\":\"urn:Rule:Night\"},{\"name\":\"Day pump\"},{\"id\":7},3]," NOTE);
  COR_CHECK_STR(peerSawHeader(0, "NGSILD-Tenant"), "rules");
  COR_CHECK_STR(mcpSession.tenant, "plant");
  TOOL_OK("list_rules", "{\"match\":\"night\"}", "{\"rules\":1,\"tenant\":\"rules\",\"list\":[{\"id\":\"urn:Rule:Night\"}]," NOTE);
  TOOL_OK("list_rules", "{\"match\":\"PUMP\"}", "{\"rules\":1,\"tenant\":\"rules\",\"list\":[{\"name\":\"Day pump\"}]," NOTE);
  TOOL_OK("list_rules", "{\"match\":\"x\"}", "{\"rules\":0,\"tenant\":\"rules\",\"list\":[]," NOTE);
}



COR_TEST(noRules)
{
  const char* none = "{\"rules\":0,\"note\":\"no Rule entity in the tenant 'cep' - no corCep rules here, or corCep runs with another --rules-tenant (corMcp --rules-tenant)\"}";

  peerStart(false);
  TOOL_OK("list_rules", "{}", none);             // 404: no such tenant
  peerAnswer(RULES, 200, "[]");
  TOOL_OK("list_rules", "{}", none);

  peerAnswerV[0].body = "<html>";                 // not a broker's answer: nothing is known of the rules
  TOOL_ERROR("list_rules", "{}", "the broker's answer is not a JSON array");
  peerAnswerV[0].body = "{}";
  TOOL_ERROR("list_rules", "{}", "the broker's answer is not a JSON array");
  peerAnswerV[0].status = 403;
  COR_CHECK_STR(tool("list_rules", "{}"), "{\"status\":403,\"body\":\"{}\"}");
  COR_CHECK(toolFailed);
}



COR_TEST(dryRun)
{
  TOOL_ERROR("dry_run_rule", ARGS, "corMcp has no corCep to ask (--cep http://host:7602) - the rule cannot be replayed here; describe what it would do from its text, and say it is not tested");

  peerStart(false);
  peerAnswer("POST /dry-run", 200, "{\"fires\":[]}");
  mcpSession.cep = peerUrl;
  HAS(tool("dry_run_rule", "{}"), "are required");
  COR_CHECK(toolFailed);
  HAS(tool("dry_run_rule", "{\"rules\":[]}"), "are required");

  HAS(tool("dry_run_rule", ARGS), "{\"fires\":[],\"note\":\"nothing was written.");
  COR_CHECK_INT(toolFailed, false);
  COR_CHECK_STR(peerSawBody(0), ARGS);
  COR_CHECK_STR(peerSawHeader(0, "Content-Type"), "application/json");
  COR_CHECK_STR(peerSawHeader(0, "Authorization"), NULL);
  mcpSession.token = "tok";
  tool("dry_run_rule", ARGS);
  COR_CHECK_STR(peerSawHeader(1, "Authorization"), "Bearer tok");
}



COR_TEST(dryRunErrors)
{
  peerStart(false);
  mcpSession.cep = peerUrl;
  HAS(tool("dry_run_rule", ARGS), "corCep's dry run is off");
  COR_CHECK(toolFailed);
  peerAnswer("POST /dry-run", 401, "");
  HAS(tool("dry_run_rule", ARGS), "corCep did not take the user's token");
  peerAnswerV[0].status = 403;
  HAS(tool("dry_run_rule", ARGS), "lacks corCep's editor role");
  peerAnswerV[0].status = 400;
  TOOL_ERROR("dry_run_rule", ARGS, "corCep answered 400: ");
  peerAnswerV[0].body   = "no";
  TOOL_ERROR("dry_run_rule", ARGS, "corCep answered 400: no");
  peerAnswerV[0].status = 200;
  TOOL_ERROR("dry_run_rule", ARGS, "corCep answered 200: no");
  peerAnswerV[0].body   = "[1]";                  // JSON, and no object
  TOOL_ERROR("dry_run_rule", ARGS, "corCep answered 200: [1]");
  peerAnswerV[0].body   = "\"fine\"";
  TOOL_ERROR("dry_run_rule", ARGS, "corCep answered 200: \\\"fine\\\"");

  mcpSession.cep = "nothing";
  TOOL_ERROR("dry_run_rule", ARGS, "corCep at nothing did not answer");
  peerStart(true);
  mcpSession.cep = peerUrl;
  HAS(tool("dry_run_rule", ARGS), " did not answer");
  COR_CHECK(toolFailed);
}



static CorRestClientMulti* noMulti(int capacity)
{
  return NULL;
}

static int notAdded(CorRestClientMulti* mP, CorRestVerb verb, const char* url, CorRestKeyValue* hV, int hN, const char* body, int bodyLen, CorAlloc* allocP, void* userP)
{
  return -1;
}

COR_TEST(noMemory)
{
  mcpSession.cep = "http://h";
  corRestClientMultiAddMock = notAdded;
  TOOL_ERROR("dry_run_rule", ARGS, "the URL http://h/dry-run could not be used");
  corRestClientMultiCreateMock = noMulti;
  TOOL_ERROR("dry_run_rule", ARGS, "out of memory");
}
#endif  // mocks
