#include <netchaos/netchaos.hpp>
#include <chrono>
#include <cstddef>
#include <iostream>
#include <utility>
int main(){netchaos::FaultProfile p;p.loss_rate=.02;p.base_latency=std::chrono::milliseconds{45};p.jitter=std::chrono::milliseconds{8};p.reorder_rate=.03;p.reorder_delay=std::chrono::milliseconds{70};netchaos::VirtualNetwork link{p,20261231};netchaos::Packet packet{.id=1,.source=101,.destination=202,.sequence=1,.payload={std::byte{0x10},std::byte{0x20}}};if(!link.send(std::move(packet),netchaos::SimTime{0}))return 1;auto delivered=link.receive_ready(std::chrono::seconds{1});std::cout<<"Delivered "<<delivered.size()<<" packet(s); dropped "<<link.stats().dropped<<".\\n";return 0;}
