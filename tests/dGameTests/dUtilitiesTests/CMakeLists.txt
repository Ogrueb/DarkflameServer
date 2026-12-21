set(DUTILITIES_TESTS
	"CombatBotTests.cpp"
)

# Get the folder name and prepend it to the files above
get_filename_component(thisFolderName ${CMAKE_CURRENT_SOURCE_DIR} NAME)
list(TRANSFORM DUTILITIES_TESTS PREPEND "${thisFolderName}/")

# Export to parent scope
set(DUTILITIES_TESTS ${DUTILITIES_TESTS} PARENT_SCOPE)
