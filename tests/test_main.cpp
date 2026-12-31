#include "test_framework.hpp"
#include <iostream>
std::vector<TestCase>& test_registry(){static std::vector<TestCase> tests;return tests;}
TestRegistrar::TestRegistrar(const char* n,void(*r)()){test_registry().push_back({n,r});}
int main(){std::size_t failed=0;for(const auto& t:test_registry()){try{t.run();std::cout<<"[PASS] "<<t.name<<'\\n';}catch(const std::exception& e){++failed;std::cerr<<"[FAIL] "<<t.name<<": "<<e.what()<<'\\n';}catch(...){++failed;std::cerr<<"[FAIL] "<<t.name<<": unknown exception\\n";}}std::cout<<(test_registry().size()-failed)<<'/'<<test_registry().size()<<" tests passed\\n";return failed==0?0:1;}
