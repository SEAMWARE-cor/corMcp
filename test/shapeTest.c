//
// FILE            shapeTest.c
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include "corTree/corTreeBuilder.h"              // corTreeObject, corTreeString, ...

#include "peer.h"



// -----------------------------------------------------------------------------
//
// alloc - an allocator for the trees
//
static CorAlloc* alloc(void)
{
  static CorAlloc a;
  corAllocBufferInit(&a, NULL, 0, 64 * 1024, NULL, "shapeTest");
  return &a;
}



// -----------------------------------------------------------------------------
//
// repeat - 'n' times the text, malloc'ed
//
static char* repeat(const char* s, int n)
{
  char* out = malloc(strlen(s) * n + 1);

  out[0] = 0;
  for (int ix = 0; ix < n; ix++)
    strcpy(out + ix * strlen(s), s);
  return out;
}



COR_TEST(longStringsAreCut)
{
  CorAlloc* aP    = alloc();
  char*     s1000 = repeat("x", 1000);
  char*     s1001 = repeat("x", 1001);
  CorNode*  nP    = corTreeString(aP, "a", s1000);

  shapeCut(aP, nP);
  COR_CHECK_STR(nP->value.s, s1000);

  nP = corTreeString(aP, "a", s1001);
  shapeCut(aP, nP);
  COR_CHECK_INT(strncmp(nP->value.s, s1000, 1000), 0);
  COR_CHECK_STR(&nP->value.s[1000], "…[+1 characters cut]");

  free(s1000);
  free(s1001);
  corAllocBufferReset(aP, false);
}



COR_TEST(aCharacterIsNotCutInTwo)
{
  CorAlloc* aP  = alloc();
  char*     s   = repeat("€", 400);             // 1200 bytes: the 1000th is the first of a character
  CorNode*  nP  = corTreeString(aP, "a", s);

  shapeCut(aP, nP);
  COR_CHECK(utf8Ok(nP->value.s));
  COR_CHECK_STR(strstr(nP->value.s, "…"), "…[+67 characters cut]");      // 333 of 400 kept
  free(s);
  corAllocBufferReset(aP, false);
}



COR_TEST(bigArraysAreCut)
{
  CorAlloc* aP   = alloc();
  CorNode*  objP = corTreeObject(aP, NULL);
  CorNode*  arrP = corTreeArray(aP, "a");

  for (int ix = 0; ix < 100; ix++)
    corTreeChildAdd(arrP, corTreeInteger(aP, NULL, ix));
  corTreeChildAdd(objP, arrP);
  shapeCut(aP, objP);
  COR_CHECK_INT(arrP->value.tail->value.i, 99);

  corTreeChildAdd(arrP, corTreeInteger(aP, NULL, 100));
  corTreeChildAdd(arrP, corTreeInteger(aP, NULL, 101));
  shapeCut(aP, objP);
  COR_CHECK_STR(arrP->value.tail->value.s, "…[+2 items cut]");
  corTreeChildAdd(arrP, corTreeInteger(aP, NULL, 7));       // the array is whole: one can be added
  COR_CHECK_INT(arrP->value.tail->value.i, 7);

  CorNode* bigP = corTreeObject(aP, NULL);        // an object is not
  for (int ix = 0; ix < 150; ix++)
  {
    char name[16];
    snprintf(name, sizeof(name), "m%d", ix);
    corTreeChildAdd(bigP, corTreeInteger(aP, name, ix));
  }
  shapeCut(aP, bigP);
  COR_CHECK_STR(bigP->value.tail->name, "m149");
  corAllocBufferReset(aP, false);
}



COR_TEST(rendersTheValueAlone)
{
  CorAlloc* aP   = alloc();
  CorNode*  objP = corTreeObject(aP, "member");

  corTreeChildAdd(objP, corTreeString(aP, "s", "a\"b\n\x01"));
  corTreeChildAdd(objP, corTreeFloat(aP, "f", 1.5));
  corTreeChildAdd(objP, corTreeNull(aP, "n"));
  COR_CHECK_STR(shapeRender(aP, objP), "{\"s\":\"a\\\"b\\n\\u0001\",\"f\":1.5,\"n\":null}");
  COR_CHECK_STR(objP->name, "member");
  corAllocBufferReset(aP, false);
}



COR_TEST(resultAndError)
{
  CorAlloc* aP   = alloc();
  CorNode*  objP = corTreeObject(aP, NULL);

  corTreeChildAdd(objP, corTreeInteger(aP, "n", 1));
  COR_CHECK_STR(shapeRender(aP, shapeResult(aP, objP, false)), "{\"content\":[{\"type\":\"text\",\"text\":\"{\\\"n\\\":1}\"}],\"structuredContent\":{\"n\":1}}");
  COR_CHECK_STR(shapeRender(aP, shapeError(aP, "no %d", 7)),
                "{\"content\":[{\"type\":\"text\",\"text\":\"{\\\"error\\\":\\\"no 7\\\"}\"}],\"structuredContent\":{\"error\":\"no 7\"},\"isError\":true}");

  char* s = repeat("€", 500);                    // longer than an error's text can be
  COR_CHECK(utf8Ok(shapeRender(aP, shapeError(aP, "%s", s))));
  COR_CHECK(utf8Ok(shapeRender(aP, shapeError(aP, "a%s", s))));
  COR_CHECK(utf8Ok(shapeRender(aP, shapeError(aP, "ab%s", s))));
  free(s);
  corAllocBufferReset(aP, false);
}



// -----------------------------------------------------------------------------
//
// brokerError - shapeBrokerError's text, for an answer of the broker
//
static const char* brokerError(CorAlloc* aP, int status, const char* body)
{
  McpResponse resp;
  CorJson     json;

  memset(&resp, 0, sizeof(resp));
  resp.status = status;
  strcpy(resp.error, "connection refused");
  resp.text = (char*) body;
  corJsonCreate(&json, aP);
  resp.body = (body != NULL) ? corJsonParse(&json, corAllocStrdup(aP, body)) : NULL;
  return shapeRender(aP, corTreeLookup(shapeBrokerError(aP, &resp), "structuredContent"));
}



COR_TEST(brokerErrors)
{
  CorAlloc* aP = alloc();

  mcpSession.broker = "http://b:1";
  COR_CHECK_STR(brokerError(aP, 0, NULL), "{\"error\":\"the broker at http://b:1 did not answer: connection refused\"}");
  COR_CHECK_STR(brokerError(aP, 400, "{\"type\":\"T\",\"title\":\"no\",\"detail\":\"why\"}"), "{\"status\":400,\"type\":\"T\",\"title\":\"no\",\"detail\":\"why\"}");
  COR_CHECK_STR(brokerError(aP, 400, "{\"type\":1,\"title\":2,\"detail\":\"why\"}"), "{\"status\":400,\"detail\":\"why\"}");
  COR_CHECK_STR(brokerError(aP, 503, NULL), "{\"status\":503}");
  COR_CHECK_STR(brokerError(aP, 502, "<html>"), "{\"status\":502,\"body\":\"<html>\"}");
  COR_CHECK_STR(brokerError(aP, 500, "[1]"), "{\"status\":500,\"body\":\"[1]\"}");
  COR_CHECK_STR(brokerError(aP, 500, "{\"message\":\"x\"}"), "{\"status\":500,\"body\":\"{\\\"message\\\":\\\"x\\\"}\"}");
  corAllocBufferReset(aP, false);
}
