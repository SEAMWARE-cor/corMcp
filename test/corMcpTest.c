//
// FILE            corMcpTest.c
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// corMcp.c is in this file, its main() renamed: the program's globals, and the program itself, run on a script of messages
//
#include <sys/wait.h>                            // waitpid

#define main corMcpMain
#include "../src/corMcp.c"
#undef main

#include "peer.h"



// -----------------------------------------------------------------------------
//
// run - the program, on 'input' as its stdin; its stdout in 'out', its stderr in 'err'; its exit status
//
static char out[256 * 1024];
static char err[64 * 1024];

static void slurp(int fd, char* buf, int size)
{
  lseek(fd, 0, SEEK_SET);
  int n = read(fd, buf, size - 1);
  buf[(n > 0) ? n : 0] = 0;
  close(fd);
}

static int run(const char* input, char* argV[])
{
  int   argC = 0;
  FILE* inP  = tmpfile();
  FILE* outP = tmpfile();
  FILE* errP = tmpfile();

  while (argV[argC] != NULL)
    ++argC;
  fputs(input, inP);
  fflush(inP);
  fflush(stdout);

  pid_t pid = fork();
  if (pid == 0)
  {
    lseek(fileno(inP), 0, SEEK_SET);
    dup2(fileno(inP),  0);
    dup2(fileno(outP), 1);
    dup2(fileno(errP), 2);
    exit(corMcpMain(argC, argV));
  }

  int status = -1;
  waitpid(pid, &status, 0);
  slurp(fileno(outP), out, sizeof(out));
  slurp(fileno(errP), err, sizeof(err));
  return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

#define RUN(input, ...)  run(input, (char*[]) { "corMcp", __VA_ARGS__, NULL })



COR_TEST(aConversation)
{
  COR_CHECK_INT(RUN("{\"id\":1,\"method\":\"ping\"}\n\n\r\n{\"method\":\"notifications/initialized\"}\n{\"id\":2,\"method\":\"ping\"}\r\n{\"id\":3,\"method\":\"nope\"}", "--broker", "http://b:1"), 0);
  COR_CHECK_STR(out, "{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{}}\n{\"jsonrpc\":\"2.0\",\"id\":2,\"result\":{}}\n"
                     "{\"jsonrpc\":\"2.0\",\"id\":3,\"error\":{\"code\":-32601,\"message\":\"Method not found: nope\"}}\n");
  COR_CHECK_STR(err, "corMcp " CORMCP_VERSION " - broker http://b:1, tenant (default), http backend, stdio\n");

  COR_CHECK_INT(RUN("", "--broker", "http://b:1"), 0);
  COR_CHECK_STR(out, "");
}



COR_TEST(theSession)
{
  peerStart(false);
  peerAnswer("POST /dry-run", 200, "{}");
  setenv("MY_TOKEN", "tok", 1);

  char broker[128];
  snprintf(broker, sizeof(broker), "%s//", peerUrl);         // slashes at the end: cut
  char* argV[] = { "corMcp", "--broker", broker, "--tenant", "plant", "--context", "http://c/x", "--token-env", "MY_TOKEN", "--limit-max", "7",
                   "--rules-tenant", "rules", "--cep", broker, "--docs", "/nonexistent", NULL };

  const char* input = "{\"id\":1,\"method\":\"tools/call\",\"params\":{\"name\":\"query_entities\",\"arguments\":{\"limit\":50}}}\n"
                      "{\"id\":2,\"method\":\"tools/call\",\"params\":{\"name\":\"list_rules\"}}\n"
                      "{\"id\":3,\"method\":\"tools/call\",\"params\":{\"name\":\"dry_run_rule\",\"arguments\":{\"rules\":[],\"events\":[]}}}\n"
                      "{\"id\":4,\"method\":\"tools/call\",\"params\":{\"name\":\"nope\"}}\n";
  COR_CHECK_INT(run(input, argV), 0);
  HAS(err, "tenant plant, http backend, stdio\n");
  HAS(err, "corMcp: tool query_entities {\"limit\":50} - error, ");
  HAS(err, "corMcp: tool list_rules {} - ok, ");
  HAS(err, "corMcp: tool nope - unknown\n");
  COR_CHECK_STR(peerSaw(0), "GET /ngsi-ld/v1/entities?options=concise&limit=7&count=true");
  COR_CHECK_STR(peerSawHeader(0, "NGSILD-Tenant"), "plant");
  COR_CHECK_STR(peerSawHeader(0, "Authorization"), "Bearer tok");
  HAS(peerSawHeader(0, "Link"), "<http://c/x>;");
  COR_CHECK_STR(peerSawHeader(1, "NGSILD-Tenant"), "rules");
  COR_CHECK_STR(peerSaw(2), "POST /dry-run");
}



COR_TEST(emptyValuesAreNone)
{
  peerStart(false);
  COR_CHECK_INT(RUN("{\"id\":1,\"method\":\"tools/call\",\"params\":{\"name\":\"list_rules\"}}\n{\"id\":2,\"method\":\"tools/call\",\"params\":{\"name\":\"list_types\"}}\n"
                    "{\"id\":3,\"method\":\"tools/call\",\"params\":{\"name\":\"dry_run_rule\"}}\n{\"id\":4,\"method\":\"tools/call\",\"params\":{\"name\":\"read_doc\"}}\n",
                    "--broker", peerUrl, "--tenant", "", "--context", "", "--rules-tenant", "", "--cep", "", "--docs", ""), 0);
  COR_CHECK_STR(peerSawHeader(0, "NGSILD-Tenant"), "cep");
  COR_CHECK_STR(peerSawHeader(1, "NGSILD-Tenant"), NULL);
  COR_CHECK_STR(peerSawHeader(1, "Link"), NULL);
  HAS(out, "corMcp has no corCep to ask");
  HAS(out, "no documentation was given to corMcp");
}



COR_TEST(theEnvironment)
{
  setenv("CORMCP_BROKER", "https://e:2/", 1);
  setenv("CORMCP_TENANT", "fromEnv", 1);
  COR_CHECK_INT(run("", (char*[]) { "corMcp", NULL }), 0);
  COR_CHECK_STR(err, "corMcp " CORMCP_VERSION " - broker https://e:2, tenant fromEnv, http backend, stdio\n");
}



COR_TEST(doesNotStart)
{
  COR_CHECK(RUN("", "--tenant", "x") != 0);        // no --broker
  HAS(out, "missing required option: --broker");
  COR_CHECK(RUN("", "--broker", "http://b", "--limit-max", "1001") != 0);
  COR_CHECK(RUN("", "--broker", "http://b", "--nope") != 0);

  COR_CHECK_INT(RUN("", "--broker", "b:1"), 1);
  COR_CHECK_STR(err, "corMcp: --broker b:1 - an http:// or https:// URL\n");

  unsetenv("NO_TOKEN");
  COR_CHECK_INT(RUN("", "--broker", "http://b", "--token-env", "NO_TOKEN"), 1);
  COR_CHECK_STR(err, "corMcp: --token-env NO_TOKEN - the variable is not set\n");
  setenv("NO_TOKEN", "", 1);
  COR_CHECK_INT(RUN("", "--broker", "http://b", "--token-env", "NO_TOKEN"), 1);
  COR_CHECK_STR(err, "corMcp: --token-env NO_TOKEN - the variable is not set\n");
}



COR_TEST(aBadTable)
{
  options[1].longName = options[0].longName;             // a name used twice: corArgsInit refuses the table
  COR_CHECK_INT(RUN("", "--broker", "http://b"), 1);
  HAS(err, "corMcp: corArgsInit failed\n");
}
