# file(GLOB) reads [ ] * and ? as wildcards anywhere in a pattern, in the folder part too.
# A copy installed under a folder such as "Diablo III [NSD3Recomp]" then found no files at
# all (issue 338): the bracket pair was read as "one of N, 3, R, ...". Every glob here puts
# its folder through d3_glob_escape first, and relative patterns are made absolute with
# D3_GLOB_SOURCE_DIR (the escaped source folder), since CMake puts the raw one in front.
function(d3_glob_escape out path)
    # [ first: the other two add brackets of their own. A lone ] is already literal.
    string(REPLACE "[" "[[]" path "${path}")
    string(REPLACE "*" "[*]" path "${path}")
    string(REPLACE "?" "[?]" path "${path}")
    set(${out} "${path}" PARENT_SCOPE)
endfunction()
d3_glob_escape(D3_GLOB_SOURCE_DIR "${PROJECT_SOURCE_DIR}")
