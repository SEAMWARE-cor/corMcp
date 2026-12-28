//
// FILE            toolsTest.c
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include "peer.h"



#define E1  "{\"id\":\"urn:E1\",\"type\":\"Store\",\"stock\":{\"value\":3}}"
#define V1  "GET /ngsi-ld/v1"



// -----------------------------------------------------------------------------
//
// asked - the request a tool makes: its line, of the last one the peer saw
//
static const char* asked(const char* name, const char* args)
{
  int before = peerRequests;

  tool(name, args);
  return (peerRequests == before) ? "nothing" : peerSaw(peerRequests - 1);
}



COR_TEST(theList)
{
  static CorAlloc a;

  corAllocBufferInit(&a, NULL, 0, 64 * 1024, NULL, "toolsTest");
  for (int docs = 0; docs < 2; docs++)
  {
    int n    = 0;
    int rest = 0;

    mcpSession.docs = (docs == 1) ? "/nowhere" : NULL;
    for (CorNode* tP = corTreeLookup(toolsList(&a), "tools")->value.head; tP != NULL; tP = tP->next)
    {
      CorNode* schemaP = corTreeLookup(tP, "inputSchema");

      ++n;
      COR_CHECK(corTreeLookup(tP, "name")->value.s[0] != 0);
      COR_CHECK(corTreeLookup(tP, "title")->value.s[0] != 0);
      COR_CHECK(strlen(corTreeLookup(tP, "description")->value.s) > 40);
      COR_CHECK_INT(corTreeLookup(corTreeLookup(tP, "annotations"), "readOnlyHint")->value.b, true);
      COR_CHECK_INT(corTreeLookup(corTreeLookup(tP, "annotations"), "openWorldHint")->value.b, false);
      COR_CHECK_STR(corTreeLookup(schemaP, "type")->value.s, "object");

      CorNode* propsP    = corTreeLookup(schemaP, "properties");
      CorNode* requiredP = corTreeLookup(schemaP, "required");
      COR_CHECK_INT(propsP->type, CorObject);
      for (CorNode* rP = (requiredP != NULL) ? requiredP->value.head : NULL; rP != NULL; rP = rP->next)
      {
        ++rest;
        COR_CHECK(corTreeLookup(propsP, rP->value.s) != NULL);     // what is required is there
      }
    }
    COR_CHECK_INT(n, (docs == 1) ? 22 : 20);
    COR_CHECK(rest > 5);
  }
  corAllocBufferReset(&a, false);
}



COR_TEST(types)
{
  peerStart(false);
  peerAnswer(V1 "/types?details=true", 200, "[{\"typeName\":\"Store\"}]");
  TOOL_OK("list_types", "{}", "{\"types\":[{\"typeName\":\"Store\"}]}");

  peerAnswerV[0].body = "{}";
  TOOL_ERROR("list_types", "{}", "the broker's answer to GET /types is not a JSON array");
  peerAnswerV[0].body = "";
  TOOL_ERROR("list_types", "{}", "the broker's answer to GET /types is not a JSON array");
  peerAnswerV[0].status = 500;
  COR_CHECK_STR(tool("list_types", "{}"), "{\"status\":500}");
  COR_CHECK(toolFailed);
}



COR_TEST(attributes)
{
  peerStart(false);
  peerAnswer(V1 "/attributes?details=true", 200, "[\"stock\"]");
  peerAnswer(V1 "/types/Store", 200, "{\"typeName\":\"Store\"}");
  peerAnswer(V1 "/types/http%3A*", 200, "");
  TOOL_OK("list_attributes", "{}", "{\"attributes\":[\"stock\"]}");
  TOOL_OK("list_attributes", "{\"type\":\"\"}", "{\"attributes\":[\"stock\"]}");
  TOOL_OK("list_attributes", "{\"type\":\"Store\"}", "{\"type\":{\"typeName\":\"Store\"}}");
  COR_CHECK_STR(asked("list_attributes", "{\"type\":\"http://a/b#c d\"}"), V1 "/types/http:%2F%2Fa%2Fb%23c%20d");

  peerAnswerV[0].body = "";
  TOOL_ERROR("list_attributes", "{}", "the broker's answer to GET /attributes is not JSON");
  COR_CHECK_STR(tool("list_attributes", "{\"type\":\"None\"}"), "{\"status\":404,\"type\":\"T404\",\"title\":\"Not found\",\"detail\":\"no such\"}");
  COR_CHECK(toolFailed);
}



COR_TEST(queryFilters)
{
  peerStart(false);
  peerAnswerH("GET *", 200, "NGSILD-Results-Count: 1\r\n", "[" E1 "]");

  TOOL_OK("query_entities", "{\"type\":\"Store\"}", "{\"count\":1,\"returned\":1,\"more\":false,\"entities\":[" E1 "]}");
  COR_CHECK_STR(peerSaw(0), V1 "/entities?type=Store&options=concise&limit=20&count=true");

  COR_CHECK_STR(asked("query_entities", "{\"type\":\"(A|B);C,D\",\"ids\":[\"urn:1\",\"urn:2\"],\"idPattern\":\"urn:.*\",\"q\":\"a>1;b==\\\"x y\\\"\",\"scopeQ\":\"/A/#\",\"csf\":\"m==1\"}"),
                V1 "/entities?type=(A|B);C,D&id=urn%3A1,urn%3A2&idPattern=urn%3A.%2A&q=a%3E1%3Bb%3D%3D%22x%20y%22&scopeQ=%2FA%2F%23&csf=m%3D%3D1&options=concise&limit=20&count=true");
  COR_CHECK_STR(asked("query_entities", "{\"type\":[\"A\",\"B\"],\"q\":null,\"ids\":[],\"scopeQ\":\"\"}"), V1 "/entities?type=A,B&options=concise&limit=20&count=true");

  TOOL_ERROR("query_entities", "{\"q\":[\"a\"]}", "'q' must be a string");
  TOOL_ERROR("query_entities", "{\"type\":7}", "'type' must be a string or an array of strings");
  TOOL_ERROR("query_entities", "{\"type\":[\"A\",7]}", "'type' must be an array of strings");
}



COR_TEST(queryShape)
{
  peerStart(false);
  peerAnswer("GET *", 200, "[]");

  COR_CHECK_STR(asked("query_entities", "{\"type\":\"S\",\"pick\":[\"stock\",\"name\"]}"), V1 "/entities?type=S&pick=stock,name,id,type&options=concise&limit=20&count=true");
  COR_CHECK_STR(asked("query_entities", "{\"type\":\"S\",\"pick\":[\"type\",\"id\"]}"), V1 "/entities?type=S&pick=type,id&options=concise&limit=20&count=true");
  COR_CHECK_STR(asked("query_entities", "{\"type\":\"S\",\"pick\":\"stock\"}"), V1 "/entities?type=S&pick=stock,id,type&options=concise&limit=20&count=true");
  COR_CHECK_STR(asked("query_entities", "{\"type\":\"S\",\"pick\":[],\"omit\":[\"a\"],\"datasetId\":\"urn:d\",\"lang\":\"en,es\"}"),
                V1 "/entities?type=S&omit=a&datasetId=urn%3Ad&lang=en,es&options=concise&limit=20&count=true");

  COR_CHECK_STR(asked("query_entities", "{\"format\":\"normalized\"}"), V1 "/entities?limit=20&count=true");
  COR_CHECK_STR(asked("query_entities", "{\"format\":\"simplified\"}"), V1 "/entities?options=keyValues&limit=20&count=true");
  COR_CHECK_STR(asked("query_entities", "{\"format\":null}"), V1 "/entities?options=concise&limit=20&count=true");
  TOOL_ERROR("query_entities", "{\"format\":\"xml\"}", "'format' is concise, normalized or simplified - not 'xml'");
  TOOL_ERROR("query_entities", "{\"format\":1}", "'format' must be a string");
  TOOL_ERROR("query_entities", "{\"omit\":1}", "'omit' must be a string or an array of strings");
}



COR_TEST(queryGeo)
{
  peerStart(false);
  peerAnswer("GET *", 200, "[]");

  COR_CHECK_STR(asked("query_entities", "{\"geoQ\":{\"georel\":\"near;maxDistance==2000\",\"geometry\":\"Point\",\"coordinates\":[2.29,48.85],\"geoproperty\":\"site\"}}"),
                V1 "/entities?georel=near%3BmaxDistance%3D%3D2000&geometry=Point&coordinates=%5B2.29%2C48.85%5D&geoproperty=site&options=concise&limit=20&count=true");
  COR_CHECK_STR(asked("query_entities", "{\"geoQ\":{\"georel\":\"within\",\"geometry\":\"Point\",\"coordinates\":\"[1,2]\"}}"),
                V1 "/entities?georel=within&geometry=Point&coordinates=%5B1%2C2%5D&options=concise&limit=20&count=true");
  COR_CHECK_STR(asked("query_entities", "{\"geoQ\":null}"), V1 "/entities?options=concise&limit=20&count=true");
  TOOL_ERROR("query_entities", "{\"geoQ\":\"near\"}", "'geoQ' must be an object: { georel, geometry, coordinates, geoproperty }");
  TOOL_ERROR("query_entities", "{\"geoQ\":{\"georel\":\"within\"}}", "'geoQ' needs georel and geometry (strings) and coordinates (a GeoJSON coordinates array)");
  TOOL_ERROR("query_entities", "{\"geoQ\":{\"georel\":\"within\",\"geometry\":\"Point\",\"coordinates\":7}}", "'geoQ.coordinates' must be a GeoJSON coordinates array, e.g. [-3.70, 40.41]");
}



COR_TEST(queryPages)
{
  peerStart(false);
  peerAnswerH("GET *", 200, "NGSILD-Results-Count: 30\r\n", "[1,2,3]");

  TOOL_OK("query_entities", "{\"limit\":3,\"offset\":9}", "{\"count\":30,\"returned\":3,\"more\":true,\"entities\":[1,2,3]}");
  COR_CHECK_STR(peerSaw(0), V1 "/entities?options=concise&limit=3&offset=9&count=true");
  TOOL_OK("query_entities", "{\"offset\":27}", "{\"count\":30,\"returned\":3,\"more\":false,\"entities\":[1,2,3]}");
  COR_CHECK_STR(asked("query_entities", "{\"limit\":100000000000,\"offset\":null}"), V1 "/entities?options=concise&limit=100&count=true");
  COR_CHECK_STR(asked("query_entities", "{\"limit\":null}"), V1 "/entities?options=concise&limit=20&count=true");
  TOOL_ERROR("query_entities", "{\"limit\":0}", "'limit' must be an integer, 1 or more");
  TOOL_ERROR("query_entities", "{\"limit\":\"5\"}", "'limit' must be an integer, 1 or more");
  TOOL_ERROR("query_entities", "{\"offset\":-1}", "'offset' must be an integer, 0 or more");
  TOOL_ERROR("query_entities", "{\"offset\":\"1\"}", "'offset' must be an integer, 0 or more");

  peerAnswerV[0].headers = "";                   // no count: a full page may have more after it
  TOOL_OK("query_entities", "{\"limit\":3}", "{\"returned\":3,\"more\":true,\"entities\":[1,2,3]}");
  TOOL_OK("query_entities", "{\"limit\":4}", "{\"returned\":3,\"more\":false,\"entities\":[1,2,3]}");
  peerAnswerV[0].body = "{}";
  TOOL_ERROR("query_entities", "{}", "the broker's answer is not a JSON array");
}



//
// An offset beyond an int: there is nothing more after it
//
COR_TEST(aHugeOffset)
{
  peerStart(false);
  peerAnswerH("GET *", 200, "NGSILD-Results-Count: 30\r\n", "[]");
  TOOL_OK("query_entities", "{\"offset\":4294967296}", "{\"count\":30,\"returned\":0,\"more\":false,\"entities\":[]}");
  TOOL_OK("query_entities", "{\"offset\":2147483648}", "{\"count\":30,\"returned\":0,\"more\":false,\"entities\":[]}");
  COR_CHECK_STR(peerSaw(1), V1 "/entities?options=concise&limit=20&offset=2147483648&count=true");
}



//
// --limit-max 5: a call that gives no limit does not ask for more
//
COR_TEST(theLimitIsNeverAboveTheMaximum)
{
  peerStart(false);
  peerAnswer("GET *", 200, "[]");
  mcpSession.limitMax = 5;
  COR_CHECK_STR(asked("query_entities", "{}"), V1 "/entities?options=concise&limit=5&count=true");
  COR_CHECK_STR(asked("query_entities", "{\"limit\":6}"), V1 "/entities?options=concise&limit=5&count=true");
}



COR_TEST(count)
{
  peerStart(false);
  peerAnswerH("GET *", 200, "NGSILD-Results-Count: 12345678901\r\n", "[]");
  TOOL_OK("count_entities", "{\"type\":\"S\"}", "{\"count\":12345678901}");
  COR_CHECK_STR(peerSaw(0), V1 "/entities?type=S&count=true&limit=0");
  TOOL_ERROR("count_entities", "{\"type\":1}", "'type' must be a string or an array of strings");
  peerAnswerV[0].headers = "";
  TOOL_ERROR("count_entities", "{}", "the broker did not answer with NGSILD-Results-Count");
  peerAnswerV[0].status = 400;
  COR_CHECK_STR(tool("count_entities", "{}"), "{\"status\":400,\"body\":\"[]\"}");
}



COR_TEST(entity)
{
  peerStart(false);
  peerAnswer(V1 "/entities/urn:E1?*", 200, E1);
  peerAnswer(V1 "/entities/urn:E2?*", 200, "[]");
  TOOL_OK("get_entity", "{\"id\":\"urn:E1\"}", E1);
  COR_CHECK_STR(peerSaw(0), V1 "/entities/urn:E1?options=concise");
  COR_CHECK_STR(asked("get_entity", "{\"id\":\"urn:E1\",\"pick\":\"stock\",\"format\":\"normalized\"}"), V1 "/entities/urn:E1?pick=stock,id,type");
  COR_CHECK_STR(asked("get_entity", "{\"id\":\"a/b?c#d\"}"), V1 "/entities/a%2Fb%3Fc%23d?options=concise");
  TOOL_ERROR("get_entity", "{\"id\":\"urn:E2\"}", "the broker's answer is not a JSON object");
  TOOL_ERROR("get_entity", "{}", "'id' is required (a string)");
  TOOL_ERROR("get_entity", "{\"id\":\"\"}", "'id' is required (a string)");
  TOOL_ERROR("get_entity", "{\"id\":\"urn:E1\",\"pick\":1}", "'pick' must be a string or an array of strings");
  COR_CHECK_STR(tool("get_entity", "{\"id\":\"urn:none\"}"), "{\"status\":404,\"type\":\"T404\",\"title\":\"Not found\",\"detail\":\"no such\"}");
}



COR_TEST(history)
{
  peerStart(false);
  peerAnswer(V1 "/temporal/entities/urn:E1?*", 200, E1);
  peerAnswer(V1 "/temporal/entities/urn:E2?*", 200, "[]");
  peerAnswerH(V1 "/temporal/entities?*", 200, "NGSILD-Results-Count: 1\r\n", "[" E1 "]");

  TOOL_OK("temporal", "{\"id\":\"urn:E1\",\"timerel\":\"after\",\"timeAt\":\"2026-10-01T00:00:00Z\",\"attrs\":[\"stock\"],\"lastN\":10}", E1);
  COR_CHECK_STR(peerSaw(0), V1 "/temporal/entities/urn:E1?timerel=after&timeAt=2026-10-01T00%3A00%3A00Z&lastN=10&attrs=stock");
  COR_CHECK_STR(asked("temporal", "{\"id\":\"urn:E1\",\"timerel\":\"between\",\"timeAt\":\"A\",\"endTimeAt\":\"B\",\"timeproperty\":\"createdAt\",\"format\":\"temporalValues\"}"),
                V1 "/temporal/entities/urn:E1?timerel=between&timeAt=A&endTimeAt=B&timeproperty=createdAt&options=temporalValues");
  COR_CHECK_STR(asked("temporal", "{\"id\":\"urn:E1\",\"timerel\":\"before\",\"timeAt\":\"A\",\"aggrMethods\":[\"avg\",\"min\"],\"aggrPeriodDuration\":\"PT1H\",\"format\":\"x\"}"),
                V1 "/temporal/entities/urn:E1?timerel=before&timeAt=A&aggrMethods=avg,min&aggrPeriodDuration=PT1H&options=aggregatedValues");
  TOOL_OK("temporal", "{\"type\":\"Store\",\"timerel\":\"before\",\"timeAt\":\"A\",\"aggrMethods\":null}", "{\"count\":1,\"returned\":1,\"more\":false,\"entities\":[" E1 "]}");
  COR_CHECK_STR(peerSaw(3), V1 "/temporal/entities?timerel=before&timeAt=A&type=Store&limit=20&count=true");

  TOOL_ERROR("temporal", "{\"id\":\"urn:E2\",\"timerel\":\"before\",\"timeAt\":\"A\"}", "the broker's answer is not a JSON object");
  COR_CHECK_STR(tool("temporal", "{\"id\":\"urn:none\",\"timerel\":\"before\",\"timeAt\":\"A\"}"), "{\"status\":404,\"type\":\"T404\",\"title\":\"Not found\",\"detail\":\"no such\"}");
  TOOL_ERROR("temporal", "{}", "'timerel' is required (a string) - before, after or between");
  TOOL_ERROR("temporal", "{\"timerel\":\"during\"}", "'timerel' is before, after or between - not 'during'");
  TOOL_ERROR("temporal", "{\"timerel\":\"before\"}", "'timeAt' is required (a string) - ISO 8601, with timerel before");
  TOOL_ERROR("temporal", "{\"timerel\":\"between\",\"timeAt\":\"A\"}", "'endTimeAt' is required (a string) - ISO 8601, with timerel between");
  TOOL_ERROR("temporal", "{\"timerel\":\"before\",\"timeAt\":\"A\",\"lastN\":\"3\"}", "'lastN' must be an integer");
  TOOL_ERROR("temporal", "{\"timerel\":\"before\",\"timeAt\":\"A\",\"format\":3}", "'format' must be a string");
  TOOL_ERROR("temporal", "{\"timerel\":\"before\",\"timeAt\":\"A\",\"limit\":0}", "'limit' must be an integer, 1 or more");

  peerAnswerV[2].status = 501;
  COR_CHECK_STR(tool("temporal", "{\"timerel\":\"before\",\"timeAt\":\"A\"}"), "{\"status\":501,\"body\":\"[{\\\"id\\\":\\\"urn:E1\\\",\\\"type\\\":\\\"Store\\\",\\\"stock\\\":{\\\"value\\\":3}}]\"}");
}



COR_TEST(subscriptionsAndRegistrations)
{
  peerStart(false);
  peerAnswerH(V1 "/subscriptions?limit=2&offset=1&count=true", 200, "NGSILD-Results-Count: 4\r\n", "[1,2]");
  peerAnswerH(V1 "/csourceRegistrations?type=S&attrs=a,b&limit=20&count=true", 200, "NGSILD-Results-Count: 1\r\n", "[1]");
  TOOL_OK("list_subscriptions", "{\"limit\":2,\"offset\":1}", "{\"count\":4,\"returned\":2,\"more\":true,\"subscriptions\":[1,2]}");
  TOOL_OK("query_registrations", "{\"type\":\"S\",\"attrs\":[\"a\",\"b\"]}", "{\"count\":1,\"returned\":1,\"more\":false,\"registrations\":[1]}");
  TOOL_ERROR("list_subscriptions", "{\"limit\":-1}", "'limit' must be an integer, 1 or more");
  TOOL_ERROR("query_registrations", "{\"attrs\":-1}", "'attrs' must be a string or an array of strings");
  tool("list_subscriptions", "{}");
  COR_CHECK(toolFailed);
  tool("query_registrations", "{}");
  COR_CHECK(toolFailed);
}



COR_TEST(noBroker)
{
  peerStart(true);
  for (const char** t = (const char*[]) { "list_types", "list_attributes", "query_entities", "count_entities", "list_subscriptions", "query_registrations", "broker_status",
                                          "broker_config", "broker_metrics", "list_indexes", "read_log", "security_review", "list_rules", NULL }; *t != NULL; t++)
  {
    HAS(tool(*t, "{}"), "did not answer");
    COR_CHECK(toolFailed);
  }
  HAS(tool("get_entity", "{\"id\":\"x\"}"), "did not answer");
  HAS(tool("diagnose_subscription", "{\"id\":\"x\"}"), "did not answer");
  HAS(tool("diagnose_device", "{\"entity\":\"x\"}"), "did not answer");
  HAS(tool("bridge_inventory", "{\"bridge\":\"x\"}"), "did not answer");
}
