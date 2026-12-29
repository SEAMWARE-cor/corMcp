//
// FILE            sdmTest.c
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include "mocks.h"
#include "peer.h"



#if defined(__linux__)    // mocks

// -----------------------------------------------------------------------------
//
// The models - what the peer gives in GitHub's place: smart_data_model's URLs go to it
//
#define ROOT   "https://raw.githubusercontent.com/smart-data-models"
#define LIST   "GET /data-models/master/specs/AllSubjects/official_list_data_models.json"
#define MODELS "{\"officialList\":["                                                                                                        \
               "{\"repoName\":\"dataModel.Building\",\"domains\":[\"SmartCities\",7,\"SmartEnergy\"],\"dataModels\":[\"Building\",\"BuildingOperation\",3]}," \
               "{\"repoName\":\"dataModel.Device\",\"domains\":\"x\",\"dataModels\":[\"Device\",\"Building\"]},"                             \
               "{\"dataModels\":[\"Orphan\"]},"                                                                                              \
               "{\"repoName\":\"dataModel.None\"}]}"
#define NOTE   "\"note\":\"The example is NGSI-LD, normalized, with the model's @context. Give the user's entities the model's type and attribute names; "  \
               "keep its @context (or full IRIs) so others understand them; create_entities after the user's yes\"}"
#define NONE   "\"example\":\"none published (normalized NGSI-LD) - build it from the attributes\","

static int toThePeer(CorRestClientMulti* mP, CorRestVerb verb, const char* url, CorRestKeyValue* hV, int hN, const char* body, int bodyLen, CorAlloc* allocP, void* userP)
{
  static char local[2048];                       // read when the request is sent

  COR_CHECK_INT(strncmp(url, ROOT, sizeof(ROOT) - 1), 0);
  snprintf(local, sizeof(local), "%s%s", peerUrl, url + sizeof(ROOT) - 1);
  return __real_corRestClientMultiAdd(mP, verb, local, hV, hN, body, bodyLen, allocP, userP);
}

static void models(const char* list)
{
  peerStart(false);
  corRestClientMultiAddMock = toThePeer;
  mcpSession.token  = "secret";
  mcpSession.tenant = "plant";
  peerAnswer(LIST, 200, list);
}



COR_TEST(search)
{
  models(MODELS);
  TOOL_OK("smart_data_model", "{\"search\":\"BUILDINGop\"}",
          "{\"found\":1,\"modelsInAll\":5,\"models\":[{\"model\":\"BuildingOperation\",\"subject\":\"dataModel.Building\",\"domains\":\"SmartCities, SmartEnergy\"}],"
          "\"next\":\"smart_data_model { model } for its example and attributes\"}");
  COR_CHECK_STR(peerSawHeader(0, "Authorization"), NULL);       // nothing of the user's
  COR_CHECK_STR(peerSawHeader(0, "NGSILD-Tenant"), NULL);

  HAS(tool("smart_data_model", "{\"search\":\"device\"}"), "\"found\":2,");           // the subject's name: all its models
  HAS(tool("smart_data_model", "{\"search\":\"smartenergy\"}"), "\"found\":2,");      // a domain
  HAS(tool("smart_data_model", "{\"search\":\"orphan\"}"), "[{\"model\":\"Orphan\",\"subject\":\"\",\"domains\":\"\"}]");
  HAS(tool("smart_data_model", "{\"search\":\"zzz\"}"), "\"found\":0,\"modelsInAll\":5,\"models\":[]");
}



COR_TEST(subjects)
{
  models(MODELS);
  TOOL_OK("smart_data_model", "{}",
          "{\"found\":0,\"modelsInAll\":5,\"subjects\":[{\"subject\":\"dataModel.Building\",\"domains\":\"SmartCities, SmartEnergy\",\"models\":3},"
          "{\"subject\":\"dataModel.Device\",\"domains\":\"\",\"models\":2},{\"subject\":\"\",\"domains\":\"\",\"models\":1}],"
          "\"next\":\"smart_data_model { model } for its example and attributes\"}");
  HAS(tool("smart_data_model", "{\"model\":\"\",\"search\":\"\"}"), "\"subjects\":[");
}



COR_TEST(manyFound)
{
  char* list = malloc(4096);

  strcpy(list, "{\"officialList\":[{\"repoName\":\"R\",\"dataModels\":[\"M\"");
  for (int ix = 0; ix < 40; ix++)
    strcat(list, ",\"M\"");
  strcat(list, "]}]}");
  models(list);
  const char* answer = tool("smart_data_model", "{\"search\":\"m\"}");
  HAS(answer, "\"found\":41,");
  HAS(answer, "more than shown - a narrower search; then { model } for one");
  int n = 0;
  for (const char* p = answer; (p = strstr(p, "\"model\":")) != NULL; p++)
    ++n;
  COR_CHECK_INT(n, 40);
  free(list);
}



COR_TEST(aModel)
{
  models(MODELS);
  peerAnswer("GET /dataModel.Building/master/Building/examples/example-normalized.jsonld", 200, "{\"id\":\"urn:B\"}");
  peerAnswer("GET /dataModel.Building/master/Building/schema.json", 200,
             "{\"description\":\"A building\",\"required\":[\"id\",\"type\"],\"properties\":{\"floors\":{\"description\":\"How many\"},\"dup\":{}},"
             "\"allOf\":[3,{\"$ref\":\"x\"},{\"properties\":{\"dup\":{\"description\":\"again\"},\"area\":{\"description\":5}}}]}");
  TOOL_OK("smart_data_model", "{\"model\":\"building\"}",
          "{\"model\":\"Building\",\"subject\":\"dataModel.Building\",\"spec\":\"https://github.com/smart-data-models/dataModel.Building/tree/master/Building\","
          "\"description\":\"A building\",\"attributes\":{\"floors\":\"How many\",\"dup\":\"\",\"area\":\"\"},\"required\":[\"id\",\"type\"],"
          "\"example\":{\"id\":\"urn:B\"}," NOTE);
}



COR_TEST(aModelOfASubject)
{
  models(MODELS);
  TOOL_OK("smart_data_model", "{\"model\":\"Building\",\"subject\":\"datamodel.device\"}",
          "{\"model\":\"Building\",\"subject\":\"dataModel.Device\",\"spec\":\"https://github.com/smart-data-models/dataModel.Device/tree/master/Building\"," NONE NOTE);
  TOOL_ERROR("smart_data_model", "{\"model\":\"Building\",\"subject\":\"nope\"}", "no Smart Data Model 'Building' in that subject - smart_data_model { search } finds the names");
  TOOL_ERROR("smart_data_model", "{\"model\":\"Nope\"}", "no Smart Data Model 'Nope' - smart_data_model { search } finds the names");
}


//
// A model listed without its repository: there is no address to read it from
//
COR_TEST(aModelOfNoSubject)
{
  models(MODELS);
  TOOL_ERROR("smart_data_model", "{\"model\":\"Orphan\"}", "no Smart Data Model 'Orphan' - smart_data_model { search } finds the names");
}



//
// A schema that is no schema, and a description whose 300th byte is inside a character
//
COR_TEST(oddSchemas)
{
  char schema[2000];

  models(MODELS);
  peerAnswer("GET /dataModel.Device/master/Device/schema.json", 200, "{\"properties\":\"none\",\"allOf\":[{\"properties\":[1,{\"a\":2}]},\"x\"]}");
  HAS(tool("smart_data_model", "{\"model\":\"Device\"}"), "\"attributes\":{},");

  strcpy(schema, "{\"properties\":{\"a\":{\"description\":\"");
  for (int ix = 0; ix < 150; ix++)
    strcat(schema, "€");
  strcat(schema, "\"}},\"allOf\":[{\"properties\":{\"b\":{}}},{\"properties\":{\"c\":{}}},{\"properties\":{\"d\":{}}},{\"properties\":{\"e\":{}}},"
                 "{\"properties\":{\"f\":{}}},{\"properties\":{\"g\":{}}},{\"properties\":{\"h\":{}}},{\"properties\":{\"i\":{}}},{\"properties\":{\"j\":{}}}]}");
  peerAnswerV[1].body = schema;
  const char* answer = tool("smart_data_model", "{\"model\":\"Device\"}");
  HAS(answer, "€€\",\"b\":\"\"");
  HAS(answer, "\"j\":\"\"}");                    // every part's attributes
}



COR_TEST(noList)
{
  models("[]");
  HAS(tool("smart_data_model", "{}"), "the Smart Data Models list could not be read from GitHub (200)");
  COR_CHECK(toolFailed);
  peerAnswerV[0].body   = "{\"officialList\":3}";
  HAS(tool("smart_data_model", "{}"), "could not be read from GitHub (200)");
  peerAnswerV[0].body   = "";
  HAS(tool("smart_data_model", "{}"), "could not be read from GitHub (200)");
  peerAnswerV[0].status = 503;
  HAS(tool("smart_data_model", "{}"), "could not be read from GitHub (503)");
}



static CorRestClientMulti* noMulti(int capacity)
{
  return NULL;
}

static int badUrl(CorRestClientMulti* mP, CorRestVerb verb, const char* url, CorRestKeyValue* hV, int hN, const char* body, int bodyLen, CorAlloc* allocP, void* userP)
{
  return -1;
}

COR_TEST(noRequest)
{
  corRestClientMultiAddMock = badUrl;
  HAS(tool("smart_data_model", "{}"), "could not be read from GitHub (0)");
  corRestClientMultiCreateMock = noMulti;
  HAS(tool("smart_data_model", "{}"), "could not be read from GitHub (0)");
}

#endif  // mocks
