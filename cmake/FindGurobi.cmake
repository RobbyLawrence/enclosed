# FindGurobi.cmake
# Finds the Gurobi optimizer library
#
# Sets:
#   GUROBI_FOUND
#   GUROBI_INCLUDE_DIRS
#   GUROBI_LIBRARIES

if(NOT GUROBI_HOME)
    set(GUROBI_HOME "$ENV{GUROBI_HOME}")
endif()

find_path(GUROBI_INCLUDE_DIR
    NAMES gurobi_c.h
    HINTS ${GUROBI_HOME}/include
)

find_library(GUROBI_LIBRARY
    NAMES gurobi120 gurobi110 gurobi100 gurobi95
    HINTS ${GUROBI_HOME}/lib
)

find_library(GUROBI_CPP_LIBRARY
    NAMES gurobi_c++
    HINTS ${GUROBI_HOME}/lib
)

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(Gurobi
    DEFAULT_MSG
    GUROBI_LIBRARY GUROBI_CPP_LIBRARY GUROBI_INCLUDE_DIR
)

if(Gurobi_FOUND)
    set(GUROBI_INCLUDE_DIRS ${GUROBI_INCLUDE_DIR})
    set(GUROBI_LIBRARIES ${GUROBI_CPP_LIBRARY} ${GUROBI_LIBRARY})
endif()

mark_as_advanced(GUROBI_INCLUDE_DIR GUROBI_LIBRARY GUROBI_CPP_LIBRARY)
