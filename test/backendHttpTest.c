//
// FILE            backendHttpTest.c
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include "mocks.h"
#include "peer.h"



// -----------------------------------------------------------------------------
//
// request - a request through the backend
//
static CorAlloc alloc;

static bool request(CorRestVerb verb, const char* path, const char* query, const char* body, McpResponse* respP)
{
  static bool first = true;

  if (first == true)
    corAllocBufferInit(&alloc, NULL, 0, 64 * 1024, NULL, "backendHttpTest");
  first = false;
  return mcpBackendHttp.request(&alloc, verb, path, query, body, respP);
}



COR_TEST(theRequest)
{
  McpResponse resp;

  peerStart(false);
  peerAnswerH("GET /ngsi-ld/v1/entities?type=T", 200, "NGSILD-Results-Count: 7\r\n", "[1]");
  COR_CHECK_STR(mcpBackendHttp.name, "http");
  COR_CHECK(request(CorVerbGet, "/entities", "type=T", NULL, &resp));
  COR_CHECK_INT(resp.status, 200);
  COR_CHECK_INT(resp.count, 7);
  COR_CHECK_STR(resp.text, "[1]");
  COR_CHECK_INT(resp.body->type, CorArray);
  COR_CHECK_STR(resp.error, "");
  COR_CHECK_STR(peerSawHeader(0, "Accept"), "application/json");
  COR_CHECK_STR(peerSawHeader(0, "Content-Type"), NULL);
  COR_CHECK_STR(peerSawHeader(0, "NGSILD-Tenant"), NULL);
  COR_CHECK_STR(peerSawHeader(0, "Link"), NULL);
  COR_CHECK_STR(peerSawHeader(0, "Authorization"), NULL);
}



COR_TEST(theSession)
{
  McpResponse resp;

  peerStart(false);
  peerAnswer("POST /admin/x", 201, "");
  mcpSession.tenant  = "plant";
  mcpSession.context = "http://c/ctx.jsonld";
  mcpSession.token   = "abc.def";
  COR_CHECK(request(CorVerbPost, "/admin/x", "", "{\"a\":1}", &resp));
  COR_CHECK_INT(resp.status, 201);
  COR_CHECK_INT(resp.count, -1);
  COR_CHECK_STR(resp.text, NULL);
  COR_CHECK(resp.body == NULL);
  COR_CHECK_STR(peerSaw(0), "POST /admin/x");    // the admin API is not under /ngsi-ld/v1, and no "?" for an empty query
  COR_CHECK_STR(peerSawBody(0), "{\"a\":1}");
  COR_CHECK_STR(peerSawHeader(0, "Content-Type"), "application/json");
  COR_CHECK_STR(peerSawHeader(0, "NGSILD-Tenant"), "plant");
  COR_CHECK_STR(peerSawHeader(0, "Link"), "<http://c/ctx.jsonld>; rel=\"http://www.w3.org/ns/json-ld#context\"; type=\"application/ld+json\"");
  COR_CHECK_STR(peerSawHeader(0, "Authorization"), "Bearer abc.def");
}



//
// An @context URL of 2000 characters - signed, for one: the whole Link goes out
//
COR_TEST(aLongContext)
{
  McpResponse resp;
  char        context[2001];
  char        link[2200];

  memset(context, 'c', 2000);
  memcpy(context, "http://c/", 9);
  context[2000] = 0;
  snprintf(link, sizeof(link), "<%s>; rel=\"http://www.w3.org/ns/json-ld#context\"; type=\"application/ld+json\"", context);

  peerStart(false);
  peerAnswer("GET *", 200, "[]");
  mcpSession.context = context;
  COR_CHECK(request(CorVerbGet, "/types", NULL, NULL, &resp));
  COR_CHECK_STR(peerSawHeader(0, "Link"), link);
}



COR_TEST(notJson)
{
  McpResponse resp;

  peerStart(false);
  peerAnswer("GET *", 200, "# HELP x\nx 1\n");
  COR_CHECK(request(CorVerbGet, "/admin/metrics", NULL, NULL, &resp));
  COR_CHECK_STR(resp.text, "# HELP x\nx 1\n");
  COR_CHECK(resp.body == NULL);
}



COR_TEST(noBroker)
{
  McpResponse resp;

  peerStart(true);
  COR_CHECK_INT(request(CorVerbGet, "/types", NULL, NULL, &resp), false);
  COR_CHECK_INT(resp.status, 0);
  COR_CHECK(resp.error[0] != 0);
  COR_CHECK(resp.body == NULL);

  mcpSession.broker = "nothing";
  COR_CHECK_INT(request(CorVerbGet, "/types", NULL, NULL, &resp), false);
  COR_CHECK_INT(resp.status, 0);
  COR_CHECK_STR(resp.error, "Malformed URL");
}



COR_TEST(noAnswer)
{
  McpResponse resp;

  peerStart(false);
  peerAnswer("GET *", 0, "");                    // the connection closed
  COR_CHECK_INT(request(CorVerbGet, "/types", NULL, NULL, &resp), false);
  COR_CHECK_INT(resp.status, 0);
  COR_CHECK(resp.error[0] != 0);
}



#if defined(__linux__)    // mocks
static CorRestClientMulti* noMulti(int capacity)
{
  return NULL;
}

static CorRestClientResponse* noResponse(CorRestClientMulti* mP, int ix)
{
  return NULL;
}

static int notAdded(CorRestClientMulti* mP, CorRestVerb verb, const char* url, CorRestKeyValue* hV, int hN, const char* body, int bodyLen, CorAlloc* allocP, void* userP)
{
  return -1;
}

COR_TEST(noEngine)
{
  McpResponse resp;

  peerStart(false);
  corRestClientMultiCreateMock = noMulti;
  COR_CHECK_INT(request(CorVerbGet, "/types", NULL, NULL, &resp), false);
  COR_CHECK_STR(resp.error, "out of memory");
  corRestClientMultiCreateMock = NULL;

  corRestClientMultiAddMock = notAdded;
  COR_CHECK_INT(request(CorVerbGet, "/types", NULL, NULL, &resp), false);
  HAS(resp.error, "/ngsi-ld/v1/types could not be used");
  corRestClientMultiAddMock = NULL;

  corRestClientMultiResponseMock = noResponse;
  COR_CHECK_INT(request(CorVerbGet, "/types", NULL, NULL, &resp), false);
  COR_CHECK_STR(resp.error, "no answer");
}
#endif  // mocks
