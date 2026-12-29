#ifndef CORMCP_TEST_PEER_H_
#define CORMCP_TEST_PEER_H_

//
// FILE            peer.h
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// What the tests of the tools talk to and with: a scripted HTTP server - on 127.0.0.1, a port the system gives - and a
// tools/call, whole: the JSON-RPC message in, the tool's result out
//
#include <arpa/inet.h>                           // htonl, ntohs
#include <netinet/in.h>                          // sockaddr_in
#include <pthread.h>                             // pthread_create
#include <stdbool.h>                             // bool
#include <stdio.h>                               // snprintf
#include <stdlib.h>                              // malloc, strtol
#include <string.h>                              // strlen, strstr
#include <strings.h>                             // strncasecmp
#include <sys/socket.h>                          // socket
#include <unistd.h>                              // read, write, close

#include "corBase/corUnitTest.h"                 // COR_TEST, COR_CHECK
#include "corAlloc/corAllocBufferInit.h"         // corAllocBufferInit
#include "corAlloc/corAllocBufferReset.h"        // corAllocBufferReset
#include "corAlloc/corAllocStrdup.h"             // corAllocStrdup
#include "corJson/CorJson.h"                     // CorJson
#include "corJson/corJsonCreate.h"               // corJsonCreate
#include "corJson/corJsonParse.h"                // corJsonParse
#include "corTree/corTreeLookup.h"               // corTreeLookup

#include "../src/corMcp.h"



// -----------------------------------------------------------------------------
//
// peerAnswer - what the peer answers "GET /path?query" with; "GET /path*": every request that starts so. The first that
// matches; none does: a 404 with a ProblemDetails. status 0: 'body' is the whole of what is written, as it is
//
typedef struct PeerAnswer
{
  const char*  request;
  int          status;
  const char*  headers;                          // more headers, each with its \r\n
  const char*  body;
} PeerAnswer;

static PeerAnswer       peerAnswerV[64];
static int              peerAnswers  = 0;
__attribute__((used)) static char* peerRequestV[64];      // what it was sent, whole
static int              peerRequests = 0;
static int              peerFd       = -1;
static char             peerUrl[64];

__attribute__((unused)) static void peerAnswerH(const char* request, int status, const char* headers, const char* body)
{
  peerAnswerV[peerAnswers++] = (PeerAnswer) { request, status, headers, body };
}

__attribute__((unused)) static void peerAnswer(const char* request, int status, const char* body)
{
  peerAnswerH(request, status, "", body);
}



// -----------------------------------------------------------------------------
//
// peerThread - one connection, one request, one answer
//
static void* peerThread(void* arg)
{
  int fd;

  while ((fd = accept(peerFd, NULL, NULL)) >= 0)
  {
    int   size = 256 * 1024;
    int   got  = 0;
    int   want = 0;
    char* buf  = malloc(size + 1);

    while ((want == 0) || (got < want))
    {
      ssize_t n = read(fd, buf + got, size - got);
      if (n <= 0)
        break;
      got     += (int) n;
      buf[got] = 0;

      char* end = strstr(buf, "\r\n\r\n");
      if ((want == 0) && (end != NULL))
      {
        char* clP = strcasestr(buf, "\r\nContent-Length:");
        want = (int) (end + 4 - buf) + ((clP != NULL) ? (int) strtol(clP + 17, NULL, 10) : 0);
      }
    }
    buf[got] = 0;
    bool kept = (peerRequests < 64);
    if (kept == true)
      peerRequestV[peerRequests++] = buf;

    char* eol  = strstr(buf, " HTTP/1.1");
    int   len  = (eol != NULL) ? (int) (eol - buf) : 0;
    char* out  = NULL;

    for (int ix = 0; (ix < peerAnswers) && (out == NULL); ix++)
    {
      PeerAnswer* aP   = &peerAnswerV[ix];
      int         rLen = strlen(aP->request);
      bool        hit  = (aP->request[rLen - 1] == '*') ? (strncmp(buf, aP->request, rLen - 1) == 0) : ((rLen == len) && (strncmp(buf, aP->request, len) == 0));

      if (hit == false)
        continue;
      out = malloc(strlen(aP->body) + strlen(aP->headers) + 256);
      if (aP->status == 0)
        strcpy(out, aP->body);
      else
        sprintf(out, "HTTP/1.1 %d X\r\nContent-Length: %d\r\nConnection: close\r\n%s\r\n%s", aP->status, (int) strlen(aP->body), aP->headers, aP->body);
    }
    if (out == NULL)
      out = strdup("HTTP/1.1 404 Not Found\r\nContent-Length: 54\r\nConnection: close\r\n\r\n{\"type\":\"T404\",\"title\":\"Not found\",\"detail\":\"no such\"}");

    for (size_t sent = 0, all = strlen(out); sent < all; )
    {
      ssize_t n = write(fd, out + sent, all - sent);
      if (n <= 0)
        break;
      sent += n;
    }
    free(out);
    if (kept == false)
      free(buf);
    close(fd);
  }
  return arg;
}



// -----------------------------------------------------------------------------
//
// peerStart - the peer up, and the session's broker; closed: a port nobody listens on
//
__attribute__((unused)) static void peerStart(bool closed)
{
  struct sockaddr_in addr;
  socklen_t          len = sizeof(addr);
  pthread_t          tid;

  memset(&addr, 0, sizeof(addr));
  addr.sin_family      = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

  peerFd = socket(AF_INET, SOCK_STREAM, 0);
  COR_CHECK_INT(bind(peerFd, (struct sockaddr*) &addr, sizeof(addr)), 0);
  getsockname(peerFd, (struct sockaddr*) &addr, &len);
  snprintf(peerUrl, sizeof(peerUrl), "http://127.0.0.1:%d", ntohs(addr.sin_port));

  if (closed == false)
  {
    listen(peerFd, 16);
    pthread_create(&tid, NULL, peerThread, NULL);
    pthread_detach(tid);
  }
  else
    close(peerFd);                       // bound and not listening, macOS answers nothing at all

  mcpSession.broker      = peerUrl;
  mcpSession.limitMax    = 100;
  mcpSession.rulesTenant = "cep";
}



// -----------------------------------------------------------------------------
//
// peerSaw - the ix-th request's line ("GET /path?query") - NULL: there was none
// peerSawHeader - its header 'name', the value
//
__attribute__((unused)) static const char* peerSaw(int ix)
{
  static char line[8][4096];
  static int  slot = 0;

  if (ix >= peerRequests)
    return NULL;
  slot = (slot + 1) % 8;

  char* end = strstr(peerRequestV[ix], " HTTP/1.1");
  snprintf(line[slot], sizeof(line[slot]), "%.*s", (int) (end - peerRequestV[ix]), peerRequestV[ix]);
  return line[slot];
}

__attribute__((unused)) static const char* peerSawHeader(int ix, const char* name)
{
  static char value[8192];
  char        key[64];

  snprintf(key, sizeof(key), "\r\n%s: ", name);
  char* p = (ix < peerRequests) ? strcasestr(peerRequestV[ix], key) : NULL;
  if (p == NULL)
    return NULL;
  p += strlen(key);
  snprintf(value, sizeof(value), "%.*s", (int) strcspn(p, "\r"), p);
  return value;
}

__attribute__((unused)) static const char* peerSawBody(int ix)
{
  return strstr(peerRequestV[ix], "\r\n\r\n") + 4;
}



// -----------------------------------------------------------------------------
//
// utf8Ok - the text is UTF-8: no character cut in two
//
__attribute__((unused)) static bool utf8Ok(const char* s)
{
  for (const unsigned char* p = (const unsigned char*) s; *p != 0; )
  {
    int n = (*p < 0x80) ? 1 : ((*p >= 0xC2) && (*p < 0xE0)) ? 2 : ((*p >= 0xE0) && (*p < 0xF0)) ? 3 : ((*p >= 0xF0) && (*p < 0xF5)) ? 4 : 0;
    if (n == 0)
      return false;
    for (int ix = 1; ix < n; ix++)
      if ((p[ix] & 0xC0) != 0x80)
        return false;
    p += n;
  }
  return true;
}



// -----------------------------------------------------------------------------
//
// tool - a tools/call through rpcHandle: its structuredContent, compact; toolFailed: isError was there
//
// Whatever the tool, the answer is one line of UTF-8 JSON, has the request's id, and says the same thing twice: as text and
// as structuredContent, an object.
//
static bool      toolFailed = false;
static CorAlloc  toolAlloc;

__attribute__((unused)) static const char* tool(const char* name, const char* args)
{
  static bool first = true;
  CorJson     json;
  int         size  = strlen(args) + strlen(name) + 128;
  char*       line  = malloc(size);

  if (first == true)
    corAllocBufferInit(&toolAlloc, NULL, 0, 64 * 1024, NULL, "test");
  first = false;

  snprintf(line, size, "{\"jsonrpc\":\"2.0\",\"id\":\"t1\",\"method\":\"tools/call\",\"params\":{\"name\":\"%s\",\"arguments\":%s}}", name, args);
  char* out = rpcHandle(&toolAlloc, line);
  free(line);

  COR_CHECK(out != NULL);
  COR_CHECK(utf8Ok(out));
  COR_CHECK(strchr(out, '\n') == NULL);

  corJsonCreate(&json, &toolAlloc);
  CorNode* outP = corJsonParse(&json, corAllocStrdup(&toolAlloc, out));
  COR_CHECK((outP != NULL) && (outP->type == CorObject));
  COR_CHECK_STR(corTreeLookup(outP, "id")->value.s, "t1");

  CorNode* resultP = corTreeLookup(outP, "result");
  if (resultP == NULL)
    return out;                                  // a protocol error

  CorNode* structuredP = corTreeLookup(resultP, "structuredContent");
  CorNode* errorP      = corTreeLookup(resultP, "isError");
  COR_CHECK((structuredP != NULL) && (structuredP->type == CorObject));

  const char* text = corTreeLookup(corTreeLookup(resultP, "content")->value.head, "text")->value.s;
  COR_CHECK_STR(text, shapeRender(&toolAlloc, structuredP));
  toolFailed = (errorP != NULL) && (errorP->value.b == true);
  return text;
}

#define TOOL_OK(name, args, expected)     do { COR_CHECK_STR(tool(name, args), expected); COR_CHECK_INT(toolFailed, false); } while (0)
#define TOOL_ERROR(name, args, message)   do { COR_CHECK_STR(tool(name, args), "{\"error\":\"" message "\"}"); COR_CHECK_INT(toolFailed, true); } while (0)
#define HAS(text, part)                   COR_CHECK_STR((strstr((text), (part)) != NULL) ? (part) : (text), (part))

#endif  // CORMCP_TEST_PEER_H_
