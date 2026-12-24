# 형제 폴더가 `find_package(luil)`을 먼저 부르는 소비자다. 여기서 선 luil::의 imported target은
# 이 폴더의 것이고, 위 폴더는 같은 패키지를 다시 찾는다.
find_package(luil CONFIG REQUIRED)
check_luil_links()
add_executable(package_consumer_sibling main.cpp)
target_link_libraries(package_consumer_sibling PRIVATE luil::luil)
