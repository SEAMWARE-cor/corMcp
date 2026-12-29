//
// FILE            strTest.c
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include "peer.h"



// -----------------------------------------------------------------------------
//
// alloc - an allocator for the strings
//
static CorAlloc* alloc(void)
{
  static CorAlloc a;
  corAllocBufferInit(&a, NULL, 0, 1024, NULL, "strTest");
  return &a;
}



COR_TEST(grows)
{
  CorAlloc* aP = alloc();
  McpStr    s;

  strInit(&s, aP, 4);
  COR_CHECK_STR(s.buf, "");
  strAdd(&s, "abc");                             // three and the zero: fits
  COR_CHECK_INT(s.size, 4);
  strAdd(&s, "d");
  COR_CHECK_STR(s.buf, "abcd");
  COR_CHECK(s.size > 5);
  strAdd(&s, "");
  strAddN(&s, "efghij", 2);
  COR_CHECK_STR(s.buf, "abcdef");
  COR_CHECK_INT(s.len, 6);

  for (int ix = 0; ix < 5000; ix++)
    strAdd(&s, "0123456789");
  COR_CHECK_INT(s.len, 50006);
  COR_CHECK_INT(strlen(s.buf), 50006);
  corAllocBufferReset(aP, false);
}



COR_TEST(urlEncoded)
{
  CorAlloc* aP = alloc();
  McpStr    s;

  strInit(&s, aP, 8);
  strAddUrlEncoded(&s, "azAZ09-._~", NULL);
  COR_CHECK_STR(s.buf, "azAZ09-._~");

  strInit(&s, aP, 8);
  strAddUrlEncoded(&s, "a b&c=\"d\"#/?%+,:\n", NULL);
  COR_CHECK_STR(s.buf, "a%20b%26c%3D%22d%22%23%2F%3F%25%2B%2C%3A%0A");

  strInit(&s, aP, 8);
  strAddUrlEncoded(&s, "a,b;c:d", ",:");
  COR_CHECK_STR(s.buf, "a,b%3Bc:d");

  strInit(&s, aP, 8);
  strAddUrlEncoded(&s, "é€", NULL);             // above 0x7F: whatever the sign of a char
  COR_CHECK_STR(s.buf, "%C3%A9%E2%82%AC");
  corAllocBufferReset(aP, false);
}



//
// utf8Len - the bytes of the text that fit, no character cut in two
//
COR_TEST(utf8Cut)
{
  COR_CHECK_INT(utf8Len("abc", 10), 3);
  COR_CHECK_INT(utf8Len("abc", 2), 2);
  COR_CHECK_INT(utf8Len("", 2), 0);
  COR_CHECK_INT(utf8Len("abc", 0), 0);
  COR_CHECK_INT(utf8Len("aé", 2), 1);
  COR_CHECK_INT(utf8Len("aé", 3), 3);
  COR_CHECK_INT(utf8Len("€€", 5), 3);
  COR_CHECK_INT(utf8Len("€€", 4), 3);
  COR_CHECK_INT(utf8Len("€€", 2), 0);
  COR_CHECK_INT(utf8Len("\xF0\x9F\x8F\xA2", 3), 0);
  COR_CHECK_INT(utf8Len("\xF0\x9F\x8F\xA2", 4), 4);
  COR_CHECK_INT(utf8Len("a\xE2\x82", 10), 1);     // cut already
  COR_CHECK_INT(utf8Len("\x82\x82\x82\x82\x82", 4), 4);     // no UTF-8: as it is
}
