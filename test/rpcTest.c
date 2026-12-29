//
// FILE            rpcTest.c
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <fcntl.h>                               // open

#include "peer.h"



// -----------------------------------------------------------------------------
//
// rpc - rpcHandle on a message; NULL: no answer
//
static const char* rpc(const char* message)
{
  static CorAlloc a;
  static bool     first = true;

  if (first == true)
    corAllocBufferInit(&a, NULL, 0, 64 * 1024, NULL, "rpcTest");
  first = false;

  char* line = strdup(message);                  // an exact-length copy: a read past its end is seen
  char* out  = rpcHandle(&a, line);

  if (out != NULL)
  {
    COR_CHECK(utf8Ok(out));
    COR_CHECK(strchr(out, '\n') == NULL);
    out = corAllocStrdup(&a, out);
  }
  free(line);
  return out;
}

//
// quiet - the log of the calls (stderr) not shown
//
static void quiet(void)
{
  int fd = open("/dev/null", O_WRONLY);

  dup2(fd, 2);
  close(fd);
}

#define RPC_ERROR(id, code, message)  "{\"jsonrpc\":\"2.0\",\"id\":" id ",\"error\":{\"code\":" #code ",\"message\":\"" message "\"}}"



COR_TEST(ping)
{
  COR_CHECK_STR(rpc("{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"ping\"}"), "{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{}}");
  COR_CHECK_STR(rpc("{\"method\":\"ping\",\"params\":{},\"id\":\"a\\\"b\"}"), "{\"jsonrpc\":\"2.0\",\"id\":\"a\\\"b\",\"result\":{}}");
  COR_CHECK_STR(rpc("{\"id\":-9223372036854775807,\"method\":\"ping\"}"), "{\"jsonrpc\":\"2.0\",\"id\":-9223372036854775807,\"result\":{}}");
}



COR_TEST(notificationsAreNotAnswered)
{
  COR_CHECK_STR(rpc("{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}"), NULL);
  COR_CHECK_STR(rpc("{\"jsonrpc\":\"2.0\",\"method\":\"tools/call\",\"params\":{\"name\":\"list_types\"}}"), NULL);
  COR_CHECK_STR(rpc("{\"jsonrpc\":\"2.0\",\"id\":3,\"result\":{}}"), NULL);                       // a response
  COR_CHECK_STR(rpc("{\"jsonrpc\":\"2.0\",\"id\":3,\"error\":{\"code\":1,\"message\":\"\"}}"), NULL);
}



COR_TEST(notARequest)
{
  COR_CHECK_STR(rpc(""),            RPC_ERROR("null", -32700, "Parse error"));
  COR_CHECK_STR(rpc("{"),           RPC_ERROR("null", -32700, "Parse error"));
  COR_CHECK_STR(rpc("ping"),        RPC_ERROR("null", -32700, "Parse error"));
  COR_CHECK_STR(rpc("[]"),          RPC_ERROR("null", -32600, "Invalid Request: one JSON-RPC object per message"));
  COR_CHECK_STR(rpc("[{\"id\":1,\"method\":\"ping\"}]"), RPC_ERROR("null", -32600, "Invalid Request: one JSON-RPC object per message"));
  COR_CHECK_STR(rpc("\"ping\""),    RPC_ERROR("null", -32600, "Invalid Request: one JSON-RPC object per message"));
  COR_CHECK_STR(rpc("{}"),          RPC_ERROR("null", -32600, "Invalid Request: no method"));
  COR_CHECK_STR(rpc("{\"method\":7}"), RPC_ERROR("null", -32600, "Invalid Request: no method"));
  COR_CHECK_STR(rpc("{\"id\":null,\"method\":\"ping\"}"), RPC_ERROR("null", -32600, "Invalid Request: the id must be a string or an integer"));
  COR_CHECK_STR(rpc("{\"id\":{},\"method\":\"ping\"}"),   RPC_ERROR("null", -32600, "Invalid Request: the id must be a string or an integer"));
  COR_CHECK_STR(rpc("{\"id\":1.5,\"method\":\"ping\"}"),  RPC_ERROR("null", -32600, "Invalid Request: the id must be a string or an integer"));
}



//
// A request whose method is not a string, or is not there: the client waits for an answer to its id
//
COR_TEST(aRequestWithoutAMethodIsAnswered)
{
  COR_CHECK_STR(rpc("{\"id\":4,\"method\":7}"), RPC_ERROR("4", -32600, "Invalid Request: no method"));
  COR_CHECK_STR(rpc("{\"id\":4,\"params\":{}}"), RPC_ERROR("4", -32600, "Invalid Request: no method"));
  COR_CHECK_STR(rpc("{\"id\":[4],\"method\":null}"), RPC_ERROR("null", -32600, "Invalid Request: no method"));
}



COR_TEST(unknownMethod)
{
  COR_CHECK_STR(rpc("{\"id\":4,\"method\":\"resources/list\"}"), RPC_ERROR("4", -32601, "Method not found: resources/list"));
  COR_CHECK_STR(rpc("{\"id\":4,\"method\":\"\"}"), RPC_ERROR("4", -32601, "Method not found: "));

  char message[1000];                            // a long one, of three-byte characters: cut between two
  strcpy(message, "{\"id\":4,\"method\":\"");
  for (int ix = 0; ix < 200; ix++)
    strcat(message, "€");
  strcat(message, "\"}");
  HAS(rpc(message), "Method not found: €€€");
}



COR_TEST(initialize)
{
  const char* answer = rpc("{\"id\":0,\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"2025-03-26\",\"capabilities\":{}}}");

  HAS(answer, "\"result\":{\"protocolVersion\":\"2025-03-26\",\"capabilities\":{\"tools\":{\"listChanged\":false}},"
              "\"serverInfo\":{\"name\":\"corMcp\",\"title\":\"NGSI-LD broker\",\"version\":\"" CORMCP_VERSION "\"},\"instructions\":\"");

  HAS(rpc("{\"id\":0,\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"1999-01-01\"}}"), "\"protocolVersion\":\"2025-11-25\"");
  HAS(rpc("{\"id\":0,\"method\":\"initialize\",\"params\":{\"protocolVersion\":3}}"),              "\"protocolVersion\":\"2025-11-25\"");
  HAS(rpc("{\"id\":0,\"method\":\"initialize\",\"params\":[]}"),                                    "\"protocolVersion\":\"2025-11-25\"");
  HAS(rpc("{\"id\":0,\"method\":\"initialize\"}"),                                                 "\"protocolVersion\":\"2025-11-25\"");

  mcpSession.broker = "http://b:1";
  HAS(rpc("{\"id\":0,\"method\":\"initialize\"}"), "This session: the broker http://b:1, the default tenant.");
  mcpSession.tenant = "plant";
  HAS(rpc("{\"id\":0,\"method\":\"initialize\"}"), "This session: the broker http://b:1, the tenant 'plant'.");
}



COR_TEST(toolsListed)
{
  const char* answer = rpc("{\"id\":0,\"method\":\"tools/list\"}");

  HAS(answer, "{\"jsonrpc\":\"2.0\",\"id\":0,\"result\":{\"tools\":[{\"name\":\"list_types\",\"title\":\"Entity types\",");
  COR_CHECK(strstr(answer, "search_docs\",") == NULL);        // no --docs
}



COR_TEST(toolsCallErrors)
{
  COR_CHECK_STR(rpc("{\"id\":1,\"method\":\"tools/call\"}"),                         RPC_ERROR("1", -32602, "tools/call needs params.name"));
  COR_CHECK_STR(rpc("{\"id\":1,\"method\":\"tools/call\",\"params\":\"x\"}"),        RPC_ERROR("1", -32602, "tools/call needs params.name"));
  COR_CHECK_STR(rpc("{\"id\":1,\"method\":\"tools/call\",\"params\":{\"name\":1}}"), RPC_ERROR("1", -32602, "tools/call needs params.name"));
  COR_CHECK_STR(rpc("{\"id\":1,\"method\":\"tools/call\",\"params\":{\"name\":\"nope\"}}"), RPC_ERROR("1", -32602, "Unknown tool: nope"));
  HAS(rpc("{\"id\":1,\"method\":\"tools/call\",\"params\":{\"name\":\"get_entity\",\"arguments\":[1]}}"), "the arguments must be an object");

  char message[1000];
  strcpy(message, "{\"id\":4,\"method\":\"tools/call\",\"params\":{\"name\":\"");
  for (int ix = 0; ix < 200; ix++)
    strcat(message, "€");
  strcat(message, "\"}}");
  HAS(rpc(message), "Unknown tool: €€€");
}



//
// Every truncation of a message, and every byte of it replaced: an answer or none, never a crash
//
COR_TEST(anyMessage)
{
  const char* message = "{\"jsonrpc\":\"2.0\",\"id\":12,\"method\":\"tools/call\",\"params\":{\"name\":\"get_entity\",\"arguments\":{\"pick\":[\"a\"]}}}";
  int         len     = strlen(message);
  int         answers = 0;

  quiet();
  for (int ix = 0; ix < len; ix++)
  {
    char copy[256];

    snprintf(copy, ix + 1, "%s", message);
    COR_CHECK_STR(rpc(copy), RPC_ERROR("null", -32700, "Parse error"));

    for (int c = 1; c < 128; c++)
    {
      strcpy(copy, message);
      copy[ix] = c;
      answers += (rpc(copy) != NULL) ? 1 : 0;
    }
  }
  COR_CHECK(answers > 5000);
}



COR_TEST(deepAndHuge)
{
  int   n = 2000000;
  char* s = malloc(n + 200);

  memset(s, '[', n);
  s[n] = 0;
  COR_CHECK_STR(rpc(s), RPC_ERROR("null", -32700, "Parse error"));

  int len = sprintf(s, "{\"id\":1,\"method\":\"tools/call\",\"params\":{\"name\":\"get_entity\",\"arguments\":{\"xid\":\"");
  memset(s + len, 'a', n);
  strcpy(s + len + n, "\"}}}");
  quiet();
  HAS(rpc(s), "'id' is required (a string)");
  free(s);
}
