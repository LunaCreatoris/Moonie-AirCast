# The dns_sd shim: the seven DNS-SD calls UxPlay's lib/dnssd.c makes, implemented over ac_mdns_port.
# Public headers: dns_sd.h (for lib/ only) and aircast/dns_sd_shim.h (ac_dns_sd_bind, for the engine core).
find_package(Threads REQUIRED)
add_library(aircast_dns_sd_shim STATIC dns_sd_shim.c)
target_include_directories(aircast_dns_sd_shim PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(aircast_dns_sd_shim PUBLIC aircast::headers Threads::Threads)
aircast_strict_warnings(aircast_dns_sd_shim)
add_library(aircast::dns_sd_shim ALIAS aircast_dns_sd_shim)
