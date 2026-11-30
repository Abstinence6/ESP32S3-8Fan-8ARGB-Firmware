#include "PortableMetadata.h"
#include <cassert>
#include <iostream>
#include <string>
int main() {
    Preferences::reset();
    PortableMetadata a;
    assert(a.begin() && a.ready() && a.size()==0 && a.crc()==0);
    const std::string first="123456789",second="new layout";
    auto data=[](const std::string& s){return reinterpret_cast<const uint8_t*>(s.data());};
    const auto c1=PortableMetadata::crc32(data(first),first.size());
    const auto c2=PortableMetadata::crc32(data(second),second.size());
    assert(c1==0xcbf43926U);
    assert(!a.start(1,first.size(),c1,0));
    assert(!a.start(0,0,c1,0));
    assert(!a.start(0,PortableMetadata::Capacity+1,c1,0));
    assert(a.start(0,first.size(),c1,0));
    assert(!a.append(c1,1,data(first),4,1));
    assert(a.append(c1,0,data(first),4,1));
    assert(!a.commit(c1,2));
    assert(Preferences::writeCount()==0);
    assert(a.start(0,first.size(),c1,3));
    assert(a.append(c1,0,data(first),4,4));
    assert(a.append(c1,4,data(first)+4,first.size()-4,5));
    assert(Preferences::writeCount()==0);
    assert(a.commit(c1,6));
    assert(a.crc()==c1 && a.size()==first.size() && Preferences::writeCount()==1);
    PortableMetadata b;
    assert(b.begin() && b.crc()==c1 && b.size()==first.size());
    assert(memcmp(b.data(),data(first),first.size())==0);
    assert(b.start(c1,first.size(),c1,7));
    assert(b.append(c1,0,data(first),first.size(),8) && b.commit(c1,9));
    assert(Preferences::writeCount()==1);
    assert(!b.start(0,second.size(),c2,10));
    assert(b.start(c1,second.size(),c2,10));
    assert(!b.append(c2,0,data(second),second.size(),10+PortableMetadata::TimeoutMs+1));
    assert(b.start(c1,second.size(),c2,20));
    assert(b.append(c2,0,data(second),second.size(),21));
    Preferences::failNextWrite();
    assert(!b.commit(c2,22) && b.crc()==c1);
    assert(b.start(c1,second.size(),c2,23));
    assert(b.append(c2,0,data(second),second.size(),24));
    assert(b.commit(c2,25) && Preferences::writeCount()==2);
    PortableMetadata c;
    assert(c.begin() && c.crc()==c2 && memcmp(c.data(),data(second),second.size())==0);
    Preferences corrupt;
    assert(corrupt.begin("case-meta-v1",false));
    assert(corrupt.putBytes("snapshot",data(first),first.size())==first.size());
    PortableMetadata d;
    assert(!d.begin() && !d.ready() && !d.start(0,first.size(),c1,0));
    std::cout<<"Portable metadata NVS tests passed\n";
}
