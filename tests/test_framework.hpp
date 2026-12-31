#pragma once
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>
struct TestCase{std::string name;std::function<void()> run;};
std::vector<TestCase>& test_registry();
struct TestRegistrar{TestRegistrar(const char* name,void(*run)());};
#define NC_TEST(name) static void name(); static TestRegistrar name##_registrar{#name,&name}; static void name()
#define NC_CHECK(c) do{if(!(c))throw std::runtime_error(std::string("check failed: ")+#c+" at "+__FILE__+":"+std::to_string(__LINE__));}while(false)
