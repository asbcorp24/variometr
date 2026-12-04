#include "i18n.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
static std::vector<std::string> conversions(const char *s){
  std::vector<std::string> result;
  for(size_t i=0;s[i];++i){
    if(s[i]!='%')continue;
    size_t start=i++;
    if(s[i]=='%'){result.emplace_back("%%");continue;}
    while(s[i]&&!std::strchr("diuoxXfFeEgGcs",s[i]))++i;
    assert(s[i]);result.emplace_back(s+start,i-start+1);
  }
  return result;
}
int main(){
  assert(i18n::language()==i18n::Language::Russian);
  unsigned count=0;const auto *table=i18n::entries(count);assert(count>150);
  for(unsigned i=0;i<count;++i){
    assert(conversions(table[i].ru)==conversions(table[i].en));
    for(auto p=table[i].en;*p;++p)assert(static_cast<unsigned char>(*p)<128);
    i18n::setLanguage(0);assert(!strcmp(i18n::tr(table[i].ru),table[i].ru));
    i18n::setLanguage(1);assert(!strcmp(i18n::tr(table[i].ru),table[i].en));
    assert(!strcmp(i18n::tr(table[i].en),table[i].en));
  }
  assert(!strcmp(i18n::tr("НОВЫЙ НЕИЗВЕСТНЫЙ ТЕКСТ"),"НОВЫЙ НЕИЗВЕСТНЫЙ ТЕКСТ"));
  assert(!strcmp(i18n::tr(nullptr),""));
  i18n::setLanguage(99);assert(i18n::language()==i18n::Language::Russian);
  puts("PASS: RU/EN catalog, all English strings ASCII, identical printf tokens, runtime switching and invalid preference fallback");
}
