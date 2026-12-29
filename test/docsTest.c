//
// FILE            docsTest.c
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <sys/stat.h>                            // mkdir

#include "mocks.h"
#include "peer.h"



// -----------------------------------------------------------------------------
//
// The files - in a directory of the test's own, removed when it ends; write: a file in it, its directories made
//
static char dir[64];

static void dirRemove(void)
{
  char command[128];
  snprintf(command, sizeof(command), "rm -rf '%s'", dir);
  if (system(command) != 0)
    printf("%s is left\n", dir);
}

static const char* dirMake(void)
{
  strcpy(dir, "/tmp/corMcpDocsXXXXXX");
  COR_CHECK(mkdtemp(dir) != NULL);
  return dir;
}

static void fileWrite(const char* name, const char* text)
{
  char path[1024];

  snprintf(path, sizeof(path), "%s/%s", dir, name);
  for (char* p = path + strlen(dir) + 1; (p = strchr(p, '/')) != NULL; p++)
  {
    *p = 0;
    mkdir(path, 0755);
    *p = '/';
  }

  FILE* fP = fopen(path, "w");
  COR_CHECK(fP != NULL);
  fputs(text, fP);
  fclose(fP);
}

static void docs(const char* fmt)                // each %s: the directory
{
  static char value[512];
  snprintf(value, sizeof(value), fmt, dir, dir, dir);
  mcpSession.docs = value;
}

#define FILES(list)  "{\"files\":[" list "],\"next\":\"read_doc { file } for a file's headings, { file, section } for a section\"}"



COR_TEST(noDocs)
{
  TOOL_ERROR("search_docs", "{\"query\":\"index\"}", "no documentation was given to corMcp (--docs)");
  TOOL_ERROR("read_doc", "{}", "no documentation was given to corMcp (--docs)");
}



COR_TEST(theFiles)
{
  dirMake();
  fileWrite("doc/b.md", "# B\n");
  fileWrite("doc/a.md", "# A\n");
  fileWrite("doc/.hidden.md", "# H\n");
  fileWrite("doc/notes.txt", "# T\n");
  fileWrite("doc/md", "# T\n");
  fileWrite("doc/sub/c.md", "# C\n");
  fileWrite("doc/sub/deep/d.md", "# D\n");         // one level only
  fileWrite("doc/images/i.md", "# I\n");
  fileWrite("doc/history/h.md", "# I\n");
  fileWrite("kb/a.md", "# A2\n");
  fileWrite("CHANGELOG.md", "# Changes\n");
  char link[128];
  snprintf(link, sizeof(link), "%s/doc/broken.md", dir);
  COR_CHECK_INT(symlink("nowhere", link), 0);

  char expected[512];
  docs("%s/doc:%s/kb:/nonexistent:%s/CHANGELOG.md");
  snprintf(expected, sizeof(expected), FILES("\"a.md\",\"b.md\",\"%s/CHANGELOG.md\",\"kb/a.md\",\"sub/c.md\""), dir + 5);
  TOOL_OK("read_doc", "{}", expected);
  TOOL_OK("read_doc", "{\"file\":\"\"}", expected);
  COR_CHECK_STR(tool("read_doc", "{\"file\":\"kb/a.md\"}"), "{\"file\":\"kb/a.md\",\"sections\":[\"A2\"]}");
  COR_CHECK_STR(tool("read_doc", "{\"file\":\"c\"}"), "{\"file\":\"sub/c.md\",\"sections\":[\"C\"]}");
  COR_CHECK_STR(tool("read_doc", "{\"file\":\"c.md\"}"), "{\"file\":\"sub/c.md\",\"sections\":[\"C\"]}");
  TOOL_ERROR("read_doc", "{\"file\":\"d.md\"}", "no file 'd.md' - read_doc without arguments lists them");
  dirRemove();
}



//
// A directory given with a slash at its end: the second a.md is named after it all the same
//
COR_TEST(aSlashAtTheEnd)
{
  dirMake();
  fileWrite("doc/a.md", "# A\n");
  fileWrite("kb/a.md", "# A2\n");
  docs("%s/doc/:%s/kb/");
  TOOL_OK("read_doc", "{}", FILES("\"a.md\",\"kb/a.md\""));
  dirRemove();
}



//
// Files given with a path of no directory, or of the root's
//
COR_TEST(aFileWithoutADirectory)
{
  dirMake();
  fileWrite("a.md", "# A\n");
  fileWrite("sub/b.md", "# B\n");
  COR_CHECK_INT(chdir(dir), 0);
  mcpSession.docs = "a.md:sub/b.md";
  TOOL_OK("read_doc", "{}", FILES("\"a.md\",\"sub/b.md\""));
  dirRemove();
}



//
// A pipe among the files is none: opening it would wait for a writer
//
COR_TEST(aPipeIsNoFile)
{
  char path[128];

  dirMake();
  fileWrite("a.md", "# A\n");
  snprintf(path, sizeof(path), "%s/pipe.md", dir);
  COR_CHECK_INT(mkfifo(path, 0644), 0);
  docs("%s");
  TOOL_OK("read_doc", "{}", FILES("\"a.md\""));
  dirRemove();
}



#define GUIDE                                                                                                            \
  "Words before the first heading: a prologue.\n\n# Guide\n\nIntro.\n\n## Indexes\n\nAn index is fast.\n\n### Building\n\nIt takes a while.\n\n"      \
  "```\n# not a heading\n```\n\n##### Deep\n\nfive\n\n####### seven\n#none\n#\n\n## Memory\n\nThe budget.\n"



COR_TEST(sections)
{
  dirMake();
  fileWrite("guide.md", GUIDE);
  fileWrite("plain.md", "no heading here\n");
  fileWrite("empty.md", "");
  docs("%s");
  TOOL_OK("read_doc", "{\"file\":\"guide.md\"}", "{\"file\":\"guide.md\",\"sections\":[\"guide.md\",\"Guide\",\"  Indexes\",\"    Building\",\"  Memory\"]}");
  TOOL_OK("read_doc", "{\"file\":\"plain.md\"}", "{\"file\":\"plain.md\",\"sections\":[\"plain.md\"]}");
  TOOL_OK("read_doc", "{\"file\":\"empty.md\",\"section\":\"\"}", "{\"file\":\"empty.md\",\"sections\":[\"empty.md\"]}");

  TOOL_OK("read_doc", "{\"file\":\"guide\",\"section\":\"Memory\"}", "{\"file\":\"guide.md\",\"path\":\"Guide > Memory\",\"text\":\"## Memory\\n\\nThe budget.\\n\"}");
  TOOL_OK("read_doc", "{\"file\":\"guide\",\"section\":\"BUILD\"}",
          "{\"file\":\"guide.md\",\"path\":\"Guide > Indexes > Building\",\"text\":\"### Building\\n\\nIt takes a while.\\n\\n```\\n# not a heading\\n```\\n\\n##### Deep\\n\\nfive\\n\\n####### seven\\n#none\\n#\\n\\n\"}");
  HAS(tool("read_doc", "{\"file\":\"guide\",\"section\":\"Deep\"}"), "\"path\":\"Guide > Indexes > Building > Deep\"");
  TOOL_OK("read_doc", "{\"file\":\"plain\",\"section\":\"plain.md\"}", "{\"file\":\"plain.md\",\"path\":\"plain.md\",\"text\":\"no heading here\\n\"}");
  TOOL_OK("read_doc", "{\"file\":\"empty\",\"section\":\"empty.md\"}", "{\"file\":\"empty.md\",\"path\":\"empty.md\",\"text\":\"\"}");
  TOOL_ERROR("read_doc", "{\"file\":\"guide\",\"section\":\"nope\"}", "no section 'nope' in guide.md - read_doc { file } lists its headings");
  dirRemove();
}



//
// The text before the first heading is a section too: found, and read
//
COR_TEST(theTextBeforeTheFirstHeading)
{
  dirMake();
  fileWrite("guide.md", GUIDE);
  fileWrite("blank.md", "\n\n# Blank\n");
  docs("%s");
  TOOL_OK("search_docs", "{\"query\":\"prologue\"}",
          "{\"found\":1,\"sections\":[{\"file\":\"guide.md\",\"section\":\"guide.md\",\"path\":\"guide.md\",\"characters\":45}],\"next\":\"read_doc { file, section } for a section's text\"}");
  TOOL_OK("read_doc", "{\"file\":\"guide\",\"section\":\"guide.md\"}", "{\"file\":\"guide.md\",\"path\":\"guide.md\",\"text\":\"Words before the first heading: a prologue.\\n\\n\"}");
  TOOL_OK("read_doc", "{\"file\":\"blank\"}", "{\"file\":\"blank.md\",\"sections\":[\"Blank\"]}");
  dirRemove();
}



#if defined(__linux__)    // mocks
COR_TEST(search)
{
  dirMake();
  fileWrite("a.md", "# Indexes\n\nA declared index makes a filter fast.\nindex index index index index index index index index index index index\n\n## Slow\n\nno index here\n\n# Other\n\nnothing\n");
  docs("%s");

  const char* answer = tool("search_docs", "{\"query\":\"What is a DECLARED index?\"}");
  HAS(answer, "{\"found\":2,\"sections\":[{\"file\":\"a.md\",\"section\":\"Indexes\",\"path\":\"Indexes\",\"line\":\"A declared index makes a filter fast.\",\"characters\":146},"
              "{\"file\":\"a.md\",\"section\":\"Slow\",\"path\":\"Indexes > Slow\",\"line\":\"no index here\",\"characters\":24}]");

  HAS(tool("search_docs", "{\"query\":\"zzz\"}"), "{\"found\":0,\"sections\":[],\"note\":\"nothing - other words");
  COR_CHECK_INT(toolFailed, false);
  HAS(tool("search_docs", "{\"query\":\"other\"}"), "{\"file\":\"a.md\",\"section\":\"Other\",\"path\":\"Other\",\"characters\":");     // only in the heading: no line

  HAS(tool("search_docs", "{}"), "'query' is required");
  HAS(tool("search_docs", "{\"query\":\"\"}"), "'query' is required");
  HAS(tool("search_docs", "{\"query\":3}"), "'query' is required");
  TOOL_ERROR("search_docs", "{\"query\":\"?? of the .. x\"}", "the query has no word to look for");
  dirRemove();
}



//
// A word of the query longer than 63 characters is looked for by its first 63; the words past the twelfth are not
//
COR_TEST(oddQueries)
{
  char word[101];
  char text[300];
  char args[300];

  memset(word, 'w', 100);
  word[100] = 0;
  dirMake();
  snprintf(text, sizeof(text), "# Long\n\n%s\n\n# Last\n\nthirteenth\n", word);
  fileWrite("a.md", text);
  docs("%s");
  snprintf(args, sizeof(args), "{\"query\":\"%s zz\"}", word);
  HAS(tool("search_docs", args), "\"found\":1,");
  HAS(tool("search_docs", "{\"query\":\"q1 q2 q3 q4 q5 q6 q7 q8 q9 q10 q11 q12 thirteenth\"}"), "\"found\":0,");
  HAS(tool("search_docs", "{\"query\":\"q2 q3 q4 q5 q6 q7 q8 q9 q10 q11 q12 thirteenth\"}"), "\"found\":1,");
  dirRemove();
}



//
// Many sections as good as each other: the first eight, in the files' order; and a line longer than 300 bytes, cut
//
COR_TEST(manyHits)
{
  char* text = malloc(20000);

  text[0] = 0;
  for (int ix = 0; ix < 20; ix++)
    sprintf(text + strlen(text), "# S%02d\n\npump\n", ix);
  dirMake();
  fileWrite("a.md", text);

  strcpy(text, "# Wide\n\nvalve ");
  for (int ix = 0; ix < 200; ix++)
    strcat(text, "€");
  fileWrite("b.md", text);
  docs("%s");

  const char* answer = tool("search_docs", "{\"query\":\"pump\"}");
  HAS(answer, "{\"found\":20,");
  char* p = (char*) answer;
  for (int ix = 0; ix < 8; ix++)
  {
    char title[32];
    snprintf(title, sizeof(title), "\"section\":\"S%02d\"", ix);
    char* hit = strstr(p, title);
    COR_CHECK(hit != NULL);
    p = (hit != NULL) ? hit : p;
  }
  COR_CHECK(strstr(answer, "S08") == NULL);

  answer = tool("search_docs", "{\"query\":\"valve\"}");
  HAS(answer, "\"line\":\"valve €€");
  COR_CHECK_INT(strstr(answer, "\",\"characters\"") - strstr(answer, "valve"), 6 + 98 * 3);      // 300 at most, whole characters
  free(text);
  dirRemove();
}



// -----------------------------------------------------------------------------
//
// readAll - a section read part by part, as the model does it: with each part's nextOffset
//
static char* readAll(const char* file, const char* section, int size, int* partsP)
{
  char*     all    = calloc(1, size + 1);
  long long offset = 0;
  CorAlloc  a;

  corAllocBufferInit(&a, NULL, 0, 64 * 1024, NULL, "readAll");
  for (*partsP = 1; *partsP < 100; ++*partsP)
  {
    char    args[256];
    CorJson json;

    snprintf(args, sizeof(args), "{\"file\":\"%s\",\"section\":\"%s\",\"offset\":%lld}", file, section, offset);
    corJsonCreate(&json, &a);
    CorNode* outP  = corJsonParse(&json, corAllocStrdup(&a, tool("read_doc", args)));
    CorNode* nextP = corTreeLookup(outP, "nextOffset");

    strcat(all, corTreeLookup(outP, "text")->value.s);
    if (nextP == NULL)
      break;
    COR_CHECK_INT(corTreeLookup(outP, "characters")->value.i, size);
    COR_CHECK(nextP->value.i > offset);
    offset = nextP->value.i;
  }
  corAllocBufferReset(&a, false);
  return all;
}

COR_TEST(aLongSectionInParts)
{
  char* text = malloc(60000);
  int   parts;

  strcpy(text, "# Long\n");
  int len = strlen(text);
  for (int ix = 0; ix < 1000; ix++)
    len += sprintf(text + len, "line %d of the section, some words\n", ix);
  dirMake();
  fileWrite("a.md", text);
  docs("%s");
  char* all = readAll("a", "Long", len, &parts);
  COR_CHECK(strcmp(all, text) == 0);
  COR_CHECK_INT(parts, 3);
  free(all);
  free(text);
  dirRemove();
}

COR_TEST(aLineLongerThanAPart)
{
  char* text = malloc(60000);
  int   parts;

  strcpy(text, "# Long\n");
  int len = strlen(text);
  for (int ix = 0; ix < 11000; ix++)              // one line of 44000 bytes, two characters of two bytes each time
    len += sprintf(text + len, "%s", "éè");
  dirMake();
  fileWrite("a.md", text);
  docs("%s");
  char* all = readAll("a", "Long", len, &parts);
  COR_CHECK_INT(strlen(all), len);
  COR_CHECK(strcmp(all, text) == 0);
  free(all);
  free(text);
  dirRemove();
}



COR_TEST(anyOffset)
{
  dirMake();
  fileWrite("a.md", "# A\n\nabc é d\n");
  docs("%s");
  TOOL_OK("read_doc", "{\"file\":\"a\",\"section\":\"A\",\"offset\":7}", "{\"file\":\"a.md\",\"path\":\"A\",\"text\":\"c é d\\n\"}");
  TOOL_OK("read_doc", "{\"file\":\"a\",\"section\":\"A\",\"offset\":10}", "{\"file\":\"a.md\",\"path\":\"A\",\"text\":\" d\\n\"}");      // inside the é
  TOOL_OK("read_doc", "{\"file\":\"a\",\"section\":\"A\",\"offset\":-7}", "{\"file\":\"a.md\",\"path\":\"A\",\"text\":\"# A\\n\\nabc é d\\n\"}");
  TOOL_OK("read_doc", "{\"file\":\"a\",\"section\":\"A\",\"offset\":\"7\"}", "{\"file\":\"a.md\",\"path\":\"A\",\"text\":\"# A\\n\\nabc é d\\n\"}");
  TOOL_OK("read_doc", "{\"file\":\"a\",\"section\":\"A\",\"offset\":1000}", "{\"file\":\"a.md\",\"path\":\"A\",\"text\":\"\"}");
  TOOL_OK("read_doc", "{\"file\":\"a\",\"section\":\"A\",\"offset\":4294967296}", "{\"file\":\"a.md\",\"path\":\"A\",\"text\":\"\"}");
  TOOL_OK("read_doc", "{\"file\":\"a\",\"section\":\"A\",\"offset\":9223372036854775807}", "{\"file\":\"a.md\",\"path\":\"A\",\"text\":\"\"}");
  dirRemove();
}

COR_TEST(anOffsetPastTheSecondSection)
{
  dirMake();
  fileWrite("a.md", "# A\n\nabc\n\n# B\n\nxyz\n");
  docs("%s");
  TOOL_OK("read_doc", "{\"file\":\"a\",\"section\":\"B\",\"offset\":2147483647}", "{\"file\":\"a.md\",\"path\":\"B\",\"text\":\"\"}");
  dirRemove();
}



//
// No more than 256 files and 8192 sections are kept: the ones after them are not there, and nothing breaks
//
COR_TEST(tooManyFiles)
{
  dirMake();
  for (int ix = 0; ix < 258; ix++)
  {
    char name[32];
    snprintf(name, sizeof(name), "f%03d.md", ix);
    fileWrite(name, "# F\n");
  }
  fileWrite("sub/x.md", "# X\n");
  char list[256];
  snprintf(list, sizeof(list), "%s:%s/f001.md", dir, dir);
  mcpSession.docs = list;
  const char* answer = tool("read_doc", "{}");
  int         n      = 0;
  for (const char* p = answer; (p = strstr(p, ".md\"")) != NULL; p++)
    ++n;
  COR_CHECK_INT(n, 256);
  dirRemove();
}

COR_TEST(tooManySections)
{
  char* text = malloc(9000 * 8);

  text[0] = 0;
  for (int ix = 0, len = 0; ix < 8200; ix++)
    len += sprintf(text + len, "# S%d\n", ix);
  dirMake();
  fileWrite("a.md", text);
  fileWrite("b/b.md", "no heading: pump\n");
  docs("%s/a.md:%s/b");
  HAS(tool("read_doc", "{\"file\":\"a.md\",\"section\":\"S8191\"}"), "# S8191\\n");
  TOOL_OK("read_doc", "{\"file\":\"b.md\"}", "{\"file\":\"b.md\",\"sections\":[]}");
  free(text);
  dirRemove();
}



static long hugeSize(FILE* fP)
{
  return 16 * 1024 * 1024 + 1;
}

static long noSize(FILE* fP)
{
  return -1;
}

static void* noMemory(size_t size)
{
  return (size == 13) ? NULL : __real_malloc(size);
}

COR_TEST(filesThatCannotBeRead)
{
  char path[128];

  dirMake();
  fileWrite("a.md", "# A\n\n0123456");               // 12 bytes, 13 with the zero
  docs("%s");
  snprintf(path, sizeof(path), "%s/a.md", dir);

  mallocMock = noMemory;
  TOOL_OK("read_doc", "{}", FILES(""));
  dirRemove();
}

COR_TEST(aHugeFile)
{
  dirMake();
  fileWrite("a.md", "# A\n");
  docs("%s");
  ftellMock = hugeSize;
  TOOL_OK("read_doc", "{}", FILES(""));
  dirRemove();
}

COR_TEST(aFileWithoutASize)
{
  dirMake();
  fileWrite("a.md", "# A\n");
  docs("%s");
  ftellMock = noSize;
  TOOL_OK("read_doc", "{}", FILES(""));
  dirRemove();
}

COR_TEST(aFileNotForUs)
{
  char path[128];

  if (geteuid() == 0)                            // root reads any file
    return;
  dirMake();
  fileWrite("a.md", "# A\n");
  snprintf(path, sizeof(path), "%s/a.md", dir);
  chmod(path, 0);
  docs("%s");
  TOOL_OK("read_doc", "{}", FILES(""));
  dirRemove();
}
#endif  // mocks
