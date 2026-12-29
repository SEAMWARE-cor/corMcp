#ifndef CORMCP_TEST_MOCKS_H_
#define CORMCP_TEST_MOCKS_H_

//
// FILE            mocks.h
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// The functions that a test can replace - see COR_MOCK in corBase/corUnitTest.h. One line each: the makefile reads them.
//
#include <stdio.h>                               // FILE
#include <stddef.h>                              // size_t

#include "corBase/corUnitTest.h"                 // COR_MOCK
#include "corRest/corRestClient.h"               // CorRestClientMulti

COR_MOCK(void*, malloc, (size_t size), (size))
COR_MOCK(long, ftell, (FILE* fP), (fP))
COR_MOCK(CorRestClientMulti*, corRestClientMultiCreate, (int capacity), (capacity))
COR_MOCK(int, corRestClientMultiAdd, (CorRestClientMulti* mP, CorRestVerb verb, const char* url, CorRestKeyValue* hV, int hN, const char* body, int bodyLen, CorAlloc* allocP, void* userP), (mP, verb, url, hV, hN, body, bodyLen, allocP, userP))
COR_MOCK(CorRestClientResponse*, corRestClientMultiResponse, (CorRestClientMulti* mP, int ix), (mP, ix))

#endif  // CORMCP_TEST_MOCKS_H_
