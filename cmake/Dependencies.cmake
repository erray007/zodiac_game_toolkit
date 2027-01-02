include(FetchContent)
set(FETCHCONTENT_QUIET ON)
# Zodiac's changes to AngelScript (marked in the source and in THIRD_PARTY_LICENSES, as its zlib license asks): decimal literals compile to the
# nearest double or float, an exception in a nested call is no longer cleaned up twice (heap corruption) when an outer frame is in a try
# block, an engine message longer than about 1000 characters no longer crashes, an exception in a global variable's initializer or in a
# class's constructor is reported with the file its line is in, and a request to abort a running script stops it at that call, whatever is
# being called, and does not hide an uncaught exception that came before it. The garbage collection keeps up with a script that goes on
# making objects and works in small pieces for the game loop, and a destructor does not run on an object whose members were not all made.
# A signal handler or another thread can stop whatever script is running (asInterruptScripts). The arguments of a registered method that a
# script calls on a null handle are released, and so is the handle a generic function returned before it raised an exception. A bool, an 8 bit
# or a 16 bit integer reaches a native function on x86-64 Linux extended to 32 bits, which clang's functions rely on. A try block that catches
# an exception destroys every variable made within it, and none of the function's older ones. An exception that an instruction raises itself,
# such as a division, destroys the temporary object before it once. A function converted to a funcdef can be called where it stands.
# A function that gets an object by value never changes one of its caller. The lowest int64 and -0.0 are themselves in bytecode.
# A script stopped in a destructor of an early return, break or continue destroys nothing twice. Calls with
# output arguments within each other keep their temporary values apart, and a return statement writes such arguments before the variables go.
# A value on the stack counts as alive from the end of its constructor on.
# A virtual property of an object from a handle can be an output argument.
# The index of a virtual property keeps its temporary values apart from those of the rest of the expression.
# So does what an argument keeps until after the call, from the object of the method.
# A handle that is compared is not mixed up with those of the other side.
# The engine's own copies of a script's objects are the same from bytecode as from source.
# An array's list takes an object of a derived class, whatever its base class has for copies.
# A mixin class can bring the opAssign of the class that includes it.
# A script that copies an object of a class that cannot be copied does not compile, instead of crashing or losing a member.
# Named arguments in another order than the parameters keep their values.
# An output argument that is a virtual property with a handle releases that handle.
# A copy constructor can take a handle.
# A global or a member that a function's value initializes gets a copy of it, also when it is a value that can hold a handle (dictionary_value).
# The opImplCast of an object's class makes the handle for a parameter that is a reference to one.
# A dictionary gives a handle by the opCast or opImplCast of the stored object's class in the script.
# An opAssign can take a reference to a handle.
# A script function that takes any number of arguments is a compile error.
# The engine's own copies call an opAssign that is a method of another object, such as dictionary_value's, on that object.
# They end at an opAssign that throws.
# A native call on x86-64 Linux does not clear arrays that it does not use.
# The registers of a context stand next to its state in memory.
# An assignment with an inherited opAssign also copies the members that its class does not have.
# The engine makes an object itself with a factory that is a method of an object, such as that of file.
# A script that ends as the constructor of an object begins releases the constructor's arguments.
# A shared class with a deleted opAssign can be declared in several modules.
# A copy that fails at run time makes no object, and the exception names the class however deep the copy is.
# A cast operator can return a reference, and a parameter that is a reference to a handle can be cast.
# A function handle that is a reference parameter can be called where it is.
# Reading a member that the constructor has not made yet, or never made, is an exception.
# A call of a native method with one integer, such as an array's [], goes straight on to the next instruction.
# The call of a native function with a few pointers and numbers takes a quarter of the instructions.
# An object made for a parameter of any type lives as long as the reference that the function returns.
# What a member is declared with does not see the local variables of a constructor.
# An object that a native function returns together with an exception is only released if its type has a count.
# A method of another object that takes one number and returns a reference receives both objects.
# Every member of a class starts as it is declared, one with a value right after the base class's constructor, and an assignment in the constructor
# is the same as elsewhere.
# A handle that is set releases the object it had last, after it has the new one.
# A class with a member that only the member's own class can copy compiles, without a copy constructor.
# An error about the value of an assignment in parentheses is at its place in the script.
# A constructor that returns before its call to super() does not compile.
# Both objects of a copy live until it is done, whatever a destructor that runs in between does.
# A native method that takes one integer and returns a reference is called without a look at its calling convention.
# The hashes of the patches and of the script that applies them are on the command line (the script ignores them) so that FetchContent
# applies the patches again when one changes. A build configures again when one of these files changes, or it would not notice.
find_package(Git REQUIRED)
set(ZODIAC_AS_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-exact-literals.patch")
set(ZODIAC_AS_NESTED_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-nested-exception.patch")
set(ZODIAC_AS_FORMAT_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-long-format.patch")
set(ZODIAC_AS_SECTION_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-initializer-section.patch")
set(ZODIAC_AS_ABORT_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-pending-abort.patch")
set(ZODIAC_AS_COLLECTION_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-paced-collection.patch")
set(ZODIAC_AS_MEMBERS_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-unmade-members.patch")
set(ZODIAC_AS_INTERRUPT_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-interrupt.patch")
set(ZODIAC_AS_NULL_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-null-object.patch")
set(ZODIAC_AS_SMALL_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-small-arguments.patch")
set(ZODIAC_AS_CAUGHT_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-caught-exception.patch")
set(ZODIAC_AS_POSITION_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-exception-position.patch")
set(ZODIAC_AS_CALLED_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-called-function.patch")
set(ZODIAC_AS_VALUE_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-by-value.patch")
set(ZODIAC_AS_LOWEST_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-lowest-integer.patch")
set(ZODIAC_AS_EXIT_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-early-exit.patch")
set(ZODIAC_AS_OUTPUT_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-output-arguments.patch")
set(ZODIAC_AS_CONSTRUCTED_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-constructed-value.patch")
set(ZODIAC_AS_PROPERTY_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-property-object.patch")
set(ZODIAC_AS_INDEX_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-property-index.patch")
set(ZODIAC_AS_METHOD_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-method-object.patch")
set(ZODIAC_AS_COMPARISON_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-handle-comparison.patch")
set(ZODIAC_AS_COPIES_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-loaded-copies.patch")
set(ZODIAC_AS_ELEMENT_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-list-element.patch")
set(ZODIAC_AS_MIXIN_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-mixin-assignment.patch")
set(ZODIAC_AS_COPYABLE_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-not-copyable.patch")
set(ZODIAC_AS_NAMED_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-named-arguments.patch")
set(ZODIAC_AS_ASSIGNMENT_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-property-assignment.patch")
set(ZODIAC_AS_CONSTRUCTOR_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-handle-constructor.patch")
set(ZODIAC_AS_HELD_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-held-value.patch")
set(ZODIAC_AS_ARGUMENT_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-handle-argument.patch")
set(ZODIAC_AS_CAST_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-script-cast.patch")
set(ZODIAC_AS_OPERATOR_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-handle-assignment.patch")
set(ZODIAC_AS_VARIADIC_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-variadic-script.patch")
set(ZODIAC_AS_AUXILIARY_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-auxiliary-copy.patch")
set(ZODIAC_AS_STOPPED_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-stopped-copy.patch")
set(ZODIAC_AS_NATIVE_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-native-call.patch")
set(ZODIAC_AS_REGISTERS_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-near-registers.patch")
set(ZODIAC_AS_INHERITED_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-inherited-assignment.patch")
set(ZODIAC_AS_FACTORY_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-method-factory.patch")
set(ZODIAC_AS_BEGUN_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-factory-arguments.patch")
set(ZODIAC_AS_SHARED_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-shared-deleted.patch")
set(ZODIAC_AS_FAILED_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-copy-exception.patch")
set(ZODIAC_AS_CASTREF_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-cast-reference.patch")
set(ZODIAC_AS_CALLREF_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-called-reference.patch")
set(ZODIAC_AS_MISSING_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-missing-member.patch")
set(ZODIAC_AS_DISPATCH_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-own-dispatch.patch")
set(ZODIAC_AS_PLAIN_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-plain-calls.patch")
set(ZODIAC_AS_ANY_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-any-argument.patch")
set(ZODIAC_AS_SCOPE_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-member-scope.patch")
set(ZODIAC_AS_RAISED_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-raised-return.patch")
set(ZODIAC_AS_SECOND_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-second-object.patch")
set(ZODIAC_AS_ORDER_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-member-order.patch")
set(ZODIAC_AS_HANDLE_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-handle-copy.patch")
set(ZODIAC_AS_PRIVATE_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-private-copy.patch")
set(ZODIAC_AS_PLACE_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-argument-place.patch")
set(ZODIAC_AS_RETURN_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-early-return.patch")
set(ZODIAC_AS_COPIED_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-copied-objects.patch")
set(ZODIAC_AS_DIRECT_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-direct-method.patch")
set(ZODIAC_AS_INOUT_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-inout-object.patch")
set(ZODIAC_AS_SOURCE_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-copy-source.patch")
set(ZODIAC_AS_OBJECT_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-output-object.patch")
set(ZODIAC_AS_GIVEN_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-called-property.patch")
set(ZODIAC_AS_FUNCDEF_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-later-funcdef.patch")
set(ZODIAC_AS_USED_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-used-assignment.patch")
set(ZODIAC_AS_ERROR_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-constructor-argument.patch")
set(ZODIAC_AS_TEMPLATE_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-loaded-templates.patch")
set(ZODIAC_AS_LATE_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-late-globals.patch")
set(ZODIAC_AS_CLEARED_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-cleared-member.patch")
set(ZODIAC_AS_CONDITION_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-assigned-condition.patch")
set(ZODIAC_AS_OWNER_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-kept-owner.patch")
set(ZODIAC_AS_VOID_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-compared-void.patch")
set(ZODIAC_AS_MARK_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-handle-member.patch")
set(ZODIAC_AS_FILLED_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-filled-handle.patch")
set(ZODIAC_AS_DELEGATE_PATCH "${CMAKE_CURRENT_LIST_DIR}/patches/angelscript-delegate-object.patch")
set(ZODIAC_APPLY_PATCH "${CMAKE_CURRENT_LIST_DIR}/ZodiacApplyPatch.cmake")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${ZODIAC_AS_PATCH}" "${ZODIAC_AS_NESTED_PATCH}" "${ZODIAC_AS_FORMAT_PATCH}" "${ZODIAC_AS_SECTION_PATCH}" "${ZODIAC_AS_ABORT_PATCH}" "${ZODIAC_AS_COLLECTION_PATCH}" "${ZODIAC_AS_MEMBERS_PATCH}" "${ZODIAC_AS_INTERRUPT_PATCH}" "${ZODIAC_AS_NULL_PATCH}" "${ZODIAC_AS_SMALL_PATCH}" "${ZODIAC_AS_CAUGHT_PATCH}" "${ZODIAC_AS_POSITION_PATCH}" "${ZODIAC_AS_CALLED_PATCH}" "${ZODIAC_AS_VALUE_PATCH}" "${ZODIAC_AS_LOWEST_PATCH}" "${ZODIAC_AS_EXIT_PATCH}" "${ZODIAC_AS_OUTPUT_PATCH}" "${ZODIAC_AS_CONSTRUCTED_PATCH}" "${ZODIAC_AS_PROPERTY_PATCH}" "${ZODIAC_AS_INDEX_PATCH}" "${ZODIAC_AS_METHOD_PATCH}" "${ZODIAC_AS_COMPARISON_PATCH}" "${ZODIAC_AS_COPIES_PATCH}" "${ZODIAC_AS_ELEMENT_PATCH}" "${ZODIAC_AS_MIXIN_PATCH}" "${ZODIAC_AS_COPYABLE_PATCH}" "${ZODIAC_AS_NAMED_PATCH}" "${ZODIAC_AS_ASSIGNMENT_PATCH}" "${ZODIAC_AS_CONSTRUCTOR_PATCH}" "${ZODIAC_AS_HELD_PATCH}" "${ZODIAC_AS_ARGUMENT_PATCH}" "${ZODIAC_AS_CAST_PATCH}" "${ZODIAC_AS_OPERATOR_PATCH}" "${ZODIAC_AS_VARIADIC_PATCH}" "${ZODIAC_AS_AUXILIARY_PATCH}" "${ZODIAC_AS_STOPPED_PATCH}" "${ZODIAC_AS_NATIVE_PATCH}" "${ZODIAC_AS_REGISTERS_PATCH}" "${ZODIAC_AS_INHERITED_PATCH}" "${ZODIAC_AS_FACTORY_PATCH}" "${ZODIAC_AS_BEGUN_PATCH}" "${ZODIAC_AS_SHARED_PATCH}" "${ZODIAC_AS_FAILED_PATCH}" "${ZODIAC_AS_CASTREF_PATCH}" "${ZODIAC_AS_CALLREF_PATCH}" "${ZODIAC_AS_MISSING_PATCH}" "${ZODIAC_AS_DISPATCH_PATCH}" "${ZODIAC_AS_PLAIN_PATCH}" "${ZODIAC_AS_ANY_PATCH}" "${ZODIAC_AS_SCOPE_PATCH}" "${ZODIAC_AS_RAISED_PATCH}" "${ZODIAC_AS_SECOND_PATCH}" "${ZODIAC_AS_ORDER_PATCH}" "${ZODIAC_AS_HANDLE_PATCH}" "${ZODIAC_AS_PRIVATE_PATCH}" "${ZODIAC_AS_PLACE_PATCH}" "${ZODIAC_AS_RETURN_PATCH}" "${ZODIAC_AS_COPIED_PATCH}" "${ZODIAC_AS_DIRECT_PATCH}" "${ZODIAC_AS_INOUT_PATCH}" "${ZODIAC_AS_SOURCE_PATCH}" "${ZODIAC_AS_OBJECT_PATCH}" "${ZODIAC_AS_GIVEN_PATCH}" "${ZODIAC_AS_FUNCDEF_PATCH}" "${ZODIAC_AS_USED_PATCH}" "${ZODIAC_AS_ERROR_PATCH}" "${ZODIAC_AS_TEMPLATE_PATCH}" "${ZODIAC_AS_LATE_PATCH}" "${ZODIAC_AS_CLEARED_PATCH}" "${ZODIAC_AS_CONDITION_PATCH}" "${ZODIAC_AS_OWNER_PATCH}" "${ZODIAC_AS_VOID_PATCH}" "${ZODIAC_AS_MARK_PATCH}" "${ZODIAC_AS_FILLED_PATCH}" "${ZODIAC_AS_DELEGATE_PATCH}" "${ZODIAC_APPLY_PATCH}")
file(SHA256 "${ZODIAC_AS_PATCH}" ZODIAC_AS_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_NESTED_PATCH}" ZODIAC_AS_NESTED_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_FORMAT_PATCH}" ZODIAC_AS_FORMAT_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_SECTION_PATCH}" ZODIAC_AS_SECTION_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_ABORT_PATCH}" ZODIAC_AS_ABORT_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_COLLECTION_PATCH}" ZODIAC_AS_COLLECTION_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_MEMBERS_PATCH}" ZODIAC_AS_MEMBERS_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_INTERRUPT_PATCH}" ZODIAC_AS_INTERRUPT_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_NULL_PATCH}" ZODIAC_AS_NULL_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_SMALL_PATCH}" ZODIAC_AS_SMALL_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_CAUGHT_PATCH}" ZODIAC_AS_CAUGHT_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_POSITION_PATCH}" ZODIAC_AS_POSITION_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_CALLED_PATCH}" ZODIAC_AS_CALLED_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_VALUE_PATCH}" ZODIAC_AS_VALUE_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_LOWEST_PATCH}" ZODIAC_AS_LOWEST_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_EXIT_PATCH}" ZODIAC_AS_EXIT_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_OUTPUT_PATCH}" ZODIAC_AS_OUTPUT_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_CONSTRUCTED_PATCH}" ZODIAC_AS_CONSTRUCTED_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_PROPERTY_PATCH}" ZODIAC_AS_PROPERTY_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_INDEX_PATCH}" ZODIAC_AS_INDEX_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_METHOD_PATCH}" ZODIAC_AS_METHOD_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_COMPARISON_PATCH}" ZODIAC_AS_COMPARISON_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_COPIES_PATCH}" ZODIAC_AS_COPIES_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_ELEMENT_PATCH}" ZODIAC_AS_ELEMENT_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_MIXIN_PATCH}" ZODIAC_AS_MIXIN_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_COPYABLE_PATCH}" ZODIAC_AS_COPYABLE_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_NAMED_PATCH}" ZODIAC_AS_NAMED_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_ASSIGNMENT_PATCH}" ZODIAC_AS_ASSIGNMENT_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_CONSTRUCTOR_PATCH}" ZODIAC_AS_CONSTRUCTOR_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_HELD_PATCH}" ZODIAC_AS_HELD_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_ARGUMENT_PATCH}" ZODIAC_AS_ARGUMENT_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_CAST_PATCH}" ZODIAC_AS_CAST_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_OPERATOR_PATCH}" ZODIAC_AS_OPERATOR_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_VARIADIC_PATCH}" ZODIAC_AS_VARIADIC_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_AUXILIARY_PATCH}" ZODIAC_AS_AUXILIARY_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_STOPPED_PATCH}" ZODIAC_AS_STOPPED_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_NATIVE_PATCH}" ZODIAC_AS_NATIVE_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_REGISTERS_PATCH}" ZODIAC_AS_REGISTERS_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_INHERITED_PATCH}" ZODIAC_AS_INHERITED_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_FACTORY_PATCH}" ZODIAC_AS_FACTORY_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_BEGUN_PATCH}" ZODIAC_AS_BEGUN_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_SHARED_PATCH}" ZODIAC_AS_SHARED_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_FAILED_PATCH}" ZODIAC_AS_FAILED_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_CASTREF_PATCH}" ZODIAC_AS_CASTREF_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_CALLREF_PATCH}" ZODIAC_AS_CALLREF_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_MISSING_PATCH}" ZODIAC_AS_MISSING_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_DISPATCH_PATCH}" ZODIAC_AS_DISPATCH_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_PLAIN_PATCH}" ZODIAC_AS_PLAIN_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_ANY_PATCH}" ZODIAC_AS_ANY_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_SCOPE_PATCH}" ZODIAC_AS_SCOPE_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_RAISED_PATCH}" ZODIAC_AS_RAISED_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_SECOND_PATCH}" ZODIAC_AS_SECOND_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_ORDER_PATCH}" ZODIAC_AS_ORDER_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_HANDLE_PATCH}" ZODIAC_AS_HANDLE_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_PRIVATE_PATCH}" ZODIAC_AS_PRIVATE_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_PLACE_PATCH}" ZODIAC_AS_PLACE_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_RETURN_PATCH}" ZODIAC_AS_RETURN_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_COPIED_PATCH}" ZODIAC_AS_COPIED_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_DIRECT_PATCH}" ZODIAC_AS_DIRECT_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_INOUT_PATCH}" ZODIAC_AS_INOUT_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_SOURCE_PATCH}" ZODIAC_AS_SOURCE_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_OBJECT_PATCH}" ZODIAC_AS_OBJECT_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_GIVEN_PATCH}" ZODIAC_AS_GIVEN_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_FUNCDEF_PATCH}" ZODIAC_AS_FUNCDEF_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_USED_PATCH}" ZODIAC_AS_USED_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_ERROR_PATCH}" ZODIAC_AS_ERROR_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_TEMPLATE_PATCH}" ZODIAC_AS_TEMPLATE_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_LATE_PATCH}" ZODIAC_AS_LATE_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_CLEARED_PATCH}" ZODIAC_AS_CLEARED_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_CONDITION_PATCH}" ZODIAC_AS_CONDITION_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_OWNER_PATCH}" ZODIAC_AS_OWNER_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_VOID_PATCH}" ZODIAC_AS_VOID_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_MARK_PATCH}" ZODIAC_AS_MARK_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_FILLED_PATCH}" ZODIAC_AS_FILLED_PATCH_SHA256)
file(SHA256 "${ZODIAC_AS_DELEGATE_PATCH}" ZODIAC_AS_DELEGATE_PATCH_SHA256)
file(SHA256 "${ZODIAC_APPLY_PATCH}" ZODIAC_APPLY_PATCH_SHA256)
FetchContent_Declare(angelscript_sdk
URL https://www.angelcode.com/angelscript/sdk/files/angelscript_2.39.0.zip
URL_HASH SHA256=f029bea4e52c360c750d3a805b80f9317d177241fadbc8f93845e38355d11287
DOWNLOAD_EXTRACT_TIMESTAMP TRUE
PATCH_COMMAND "${CMAKE_COMMAND}" "-DGIT=${GIT_EXECUTABLE}" "-DPATCH=${ZODIAC_AS_PATCH}" "-DPATCH_2=${ZODIAC_AS_NESTED_PATCH}" "-DPATCH_3=${ZODIAC_AS_FORMAT_PATCH}" "-DPATCH_4=${ZODIAC_AS_SECTION_PATCH}" "-DPATCH_5=${ZODIAC_AS_ABORT_PATCH}" "-DPATCH_6=${ZODIAC_AS_COLLECTION_PATCH}" "-DPATCH_7=${ZODIAC_AS_MEMBERS_PATCH}" "-DPATCH_8=${ZODIAC_AS_INTERRUPT_PATCH}" "-DPATCH_9=${ZODIAC_AS_NULL_PATCH}" "-DPATCH_10=${ZODIAC_AS_SMALL_PATCH}" "-DPATCH_11=${ZODIAC_AS_CAUGHT_PATCH}" "-DPATCH_12=${ZODIAC_AS_POSITION_PATCH}" "-DPATCH_13=${ZODIAC_AS_CALLED_PATCH}" "-DPATCH_14=${ZODIAC_AS_VALUE_PATCH}" "-DPATCH_15=${ZODIAC_AS_LOWEST_PATCH}" "-DPATCH_16=${ZODIAC_AS_EXIT_PATCH}" "-DPATCH_17=${ZODIAC_AS_OUTPUT_PATCH}" "-DPATCH_18=${ZODIAC_AS_CONSTRUCTED_PATCH}" "-DPATCH_19=${ZODIAC_AS_PROPERTY_PATCH}" "-DPATCH_20=${ZODIAC_AS_INDEX_PATCH}" "-DPATCH_21=${ZODIAC_AS_METHOD_PATCH}" "-DPATCH_22=${ZODIAC_AS_COMPARISON_PATCH}" "-DPATCH_23=${ZODIAC_AS_COPIES_PATCH}" "-DPATCH_24=${ZODIAC_AS_ELEMENT_PATCH}" "-DPATCH_25=${ZODIAC_AS_MIXIN_PATCH}" "-DPATCH_26=${ZODIAC_AS_COPYABLE_PATCH}" "-DPATCH_27=${ZODIAC_AS_NAMED_PATCH}" "-DPATCH_28=${ZODIAC_AS_ASSIGNMENT_PATCH}" "-DPATCH_29=${ZODIAC_AS_CONSTRUCTOR_PATCH}" "-DPATCH_30=${ZODIAC_AS_HELD_PATCH}" "-DPATCH_31=${ZODIAC_AS_ARGUMENT_PATCH}" "-DPATCH_32=${ZODIAC_AS_CAST_PATCH}" "-DPATCH_33=${ZODIAC_AS_OPERATOR_PATCH}" "-DPATCH_34=${ZODIAC_AS_VARIADIC_PATCH}" "-DPATCH_35=${ZODIAC_AS_AUXILIARY_PATCH}" "-DPATCH_36=${ZODIAC_AS_STOPPED_PATCH}" "-DPATCH_37=${ZODIAC_AS_NATIVE_PATCH}" "-DPATCH_38=${ZODIAC_AS_REGISTERS_PATCH}" "-DPATCH_39=${ZODIAC_AS_INHERITED_PATCH}" "-DPATCH_40=${ZODIAC_AS_FACTORY_PATCH}" "-DPATCH_41=${ZODIAC_AS_BEGUN_PATCH}" "-DPATCH_42=${ZODIAC_AS_SHARED_PATCH}" "-DPATCH_43=${ZODIAC_AS_FAILED_PATCH}" "-DPATCH_44=${ZODIAC_AS_CASTREF_PATCH}" "-DPATCH_45=${ZODIAC_AS_CALLREF_PATCH}" "-DPATCH_46=${ZODIAC_AS_MISSING_PATCH}" "-DPATCH_47=${ZODIAC_AS_DISPATCH_PATCH}" "-DPATCH_48=${ZODIAC_AS_PLAIN_PATCH}" "-DPATCH_49=${ZODIAC_AS_ANY_PATCH}" "-DPATCH_50=${ZODIAC_AS_SCOPE_PATCH}" "-DPATCH_51=${ZODIAC_AS_RAISED_PATCH}" "-DPATCH_52=${ZODIAC_AS_SECOND_PATCH}" "-DPATCH_53=${ZODIAC_AS_ORDER_PATCH}" "-DPATCH_54=${ZODIAC_AS_HANDLE_PATCH}" "-DPATCH_55=${ZODIAC_AS_PRIVATE_PATCH}" "-DPATCH_56=${ZODIAC_AS_PLACE_PATCH}" "-DPATCH_57=${ZODIAC_AS_RETURN_PATCH}" "-DPATCH_58=${ZODIAC_AS_COPIED_PATCH}" "-DPATCH_59=${ZODIAC_AS_DIRECT_PATCH}" "-DPATCH_60=${ZODIAC_AS_INOUT_PATCH}" "-DPATCH_61=${ZODIAC_AS_SOURCE_PATCH}" "-DPATCH_62=${ZODIAC_AS_OBJECT_PATCH}" "-DPATCH_63=${ZODIAC_AS_GIVEN_PATCH}" "-DPATCH_64=${ZODIAC_AS_FUNCDEF_PATCH}" "-DPATCH_65=${ZODIAC_AS_USED_PATCH}" "-DPATCH_66=${ZODIAC_AS_ERROR_PATCH}" "-DPATCH_67=${ZODIAC_AS_TEMPLATE_PATCH}" "-DPATCH_68=${ZODIAC_AS_LATE_PATCH}" "-DPATCH_69=${ZODIAC_AS_CLEARED_PATCH}" "-DPATCH_70=${ZODIAC_AS_CONDITION_PATCH}" "-DPATCH_71=${ZODIAC_AS_OWNER_PATCH}" "-DPATCH_72=${ZODIAC_AS_VOID_PATCH}" "-DPATCH_73=${ZODIAC_AS_MARK_PATCH}" "-DPATCH_74=${ZODIAC_AS_FILLED_PATCH}" "-DPATCH_75=${ZODIAC_AS_DELEGATE_PATCH}" "-DPATCH_SHA256=${ZODIAC_AS_PATCH_SHA256}" "-DPATCH_2_SHA256=${ZODIAC_AS_NESTED_PATCH_SHA256}" "-DPATCH_3_SHA256=${ZODIAC_AS_FORMAT_PATCH_SHA256}" "-DPATCH_4_SHA256=${ZODIAC_AS_SECTION_PATCH_SHA256}" "-DPATCH_5_SHA256=${ZODIAC_AS_ABORT_PATCH_SHA256}" "-DPATCH_6_SHA256=${ZODIAC_AS_COLLECTION_PATCH_SHA256}" "-DPATCH_7_SHA256=${ZODIAC_AS_MEMBERS_PATCH_SHA256}" "-DPATCH_8_SHA256=${ZODIAC_AS_INTERRUPT_PATCH_SHA256}" "-DPATCH_9_SHA256=${ZODIAC_AS_NULL_PATCH_SHA256}" "-DPATCH_10_SHA256=${ZODIAC_AS_SMALL_PATCH_SHA256}" "-DPATCH_11_SHA256=${ZODIAC_AS_CAUGHT_PATCH_SHA256}" "-DPATCH_12_SHA256=${ZODIAC_AS_POSITION_PATCH_SHA256}" "-DPATCH_13_SHA256=${ZODIAC_AS_CALLED_PATCH_SHA256}" "-DPATCH_14_SHA256=${ZODIAC_AS_VALUE_PATCH_SHA256}" "-DPATCH_15_SHA256=${ZODIAC_AS_LOWEST_PATCH_SHA256}" "-DPATCH_16_SHA256=${ZODIAC_AS_EXIT_PATCH_SHA256}" "-DPATCH_17_SHA256=${ZODIAC_AS_OUTPUT_PATCH_SHA256}" "-DPATCH_18_SHA256=${ZODIAC_AS_CONSTRUCTED_PATCH_SHA256}" "-DPATCH_19_SHA256=${ZODIAC_AS_PROPERTY_PATCH_SHA256}" "-DPATCH_20_SHA256=${ZODIAC_AS_INDEX_PATCH_SHA256}" "-DPATCH_21_SHA256=${ZODIAC_AS_METHOD_PATCH_SHA256}" "-DPATCH_22_SHA256=${ZODIAC_AS_COMPARISON_PATCH_SHA256}" "-DPATCH_23_SHA256=${ZODIAC_AS_COPIES_PATCH_SHA256}" "-DPATCH_24_SHA256=${ZODIAC_AS_ELEMENT_PATCH_SHA256}" "-DPATCH_25_SHA256=${ZODIAC_AS_MIXIN_PATCH_SHA256}" "-DPATCH_26_SHA256=${ZODIAC_AS_COPYABLE_PATCH_SHA256}" "-DPATCH_27_SHA256=${ZODIAC_AS_NAMED_PATCH_SHA256}" "-DPATCH_28_SHA256=${ZODIAC_AS_ASSIGNMENT_PATCH_SHA256}" "-DPATCH_29_SHA256=${ZODIAC_AS_CONSTRUCTOR_PATCH_SHA256}" "-DPATCH_30_SHA256=${ZODIAC_AS_HELD_PATCH_SHA256}" "-DPATCH_31_SHA256=${ZODIAC_AS_ARGUMENT_PATCH_SHA256}" "-DPATCH_32_SHA256=${ZODIAC_AS_CAST_PATCH_SHA256}" "-DPATCH_33_SHA256=${ZODIAC_AS_OPERATOR_PATCH_SHA256}" "-DPATCH_34_SHA256=${ZODIAC_AS_VARIADIC_PATCH_SHA256}" "-DPATCH_35_SHA256=${ZODIAC_AS_AUXILIARY_PATCH_SHA256}" "-DPATCH_36_SHA256=${ZODIAC_AS_STOPPED_PATCH_SHA256}" "-DPATCH_37_SHA256=${ZODIAC_AS_NATIVE_PATCH_SHA256}" "-DPATCH_38_SHA256=${ZODIAC_AS_REGISTERS_PATCH_SHA256}" "-DPATCH_39_SHA256=${ZODIAC_AS_INHERITED_PATCH_SHA256}" "-DPATCH_40_SHA256=${ZODIAC_AS_FACTORY_PATCH_SHA256}" "-DPATCH_41_SHA256=${ZODIAC_AS_BEGUN_PATCH_SHA256}" "-DPATCH_42_SHA256=${ZODIAC_AS_SHARED_PATCH_SHA256}" "-DPATCH_43_SHA256=${ZODIAC_AS_FAILED_PATCH_SHA256}" "-DPATCH_44_SHA256=${ZODIAC_AS_CASTREF_PATCH_SHA256}" "-DPATCH_45_SHA256=${ZODIAC_AS_CALLREF_PATCH_SHA256}" "-DPATCH_46_SHA256=${ZODIAC_AS_MISSING_PATCH_SHA256}" "-DPATCH_47_SHA256=${ZODIAC_AS_DISPATCH_PATCH_SHA256}" "-DPATCH_48_SHA256=${ZODIAC_AS_PLAIN_PATCH_SHA256}" "-DPATCH_49_SHA256=${ZODIAC_AS_ANY_PATCH_SHA256}" "-DPATCH_50_SHA256=${ZODIAC_AS_SCOPE_PATCH_SHA256}" "-DPATCH_51_SHA256=${ZODIAC_AS_RAISED_PATCH_SHA256}" "-DPATCH_52_SHA256=${ZODIAC_AS_SECOND_PATCH_SHA256}" "-DPATCH_53_SHA256=${ZODIAC_AS_ORDER_PATCH_SHA256}" "-DPATCH_54_SHA256=${ZODIAC_AS_HANDLE_PATCH_SHA256}" "-DPATCH_55_SHA256=${ZODIAC_AS_PRIVATE_PATCH_SHA256}" "-DPATCH_56_SHA256=${ZODIAC_AS_PLACE_PATCH_SHA256}" "-DPATCH_57_SHA256=${ZODIAC_AS_RETURN_PATCH_SHA256}" "-DPATCH_58_SHA256=${ZODIAC_AS_COPIED_PATCH_SHA256}" "-DPATCH_59_SHA256=${ZODIAC_AS_DIRECT_PATCH_SHA256}" "-DPATCH_60_SHA256=${ZODIAC_AS_INOUT_PATCH_SHA256}" "-DPATCH_61_SHA256=${ZODIAC_AS_SOURCE_PATCH_SHA256}" "-DPATCH_62_SHA256=${ZODIAC_AS_OBJECT_PATCH_SHA256}" "-DPATCH_63_SHA256=${ZODIAC_AS_GIVEN_PATCH_SHA256}" "-DPATCH_64_SHA256=${ZODIAC_AS_FUNCDEF_PATCH_SHA256}" "-DPATCH_65_SHA256=${ZODIAC_AS_USED_PATCH_SHA256}" "-DPATCH_66_SHA256=${ZODIAC_AS_ERROR_PATCH_SHA256}" "-DPATCH_67_SHA256=${ZODIAC_AS_TEMPLATE_PATCH_SHA256}" "-DPATCH_68_SHA256=${ZODIAC_AS_LATE_PATCH_SHA256}" "-DPATCH_69_SHA256=${ZODIAC_AS_CLEARED_PATCH_SHA256}" "-DPATCH_70_SHA256=${ZODIAC_AS_CONDITION_PATCH_SHA256}" "-DPATCH_71_SHA256=${ZODIAC_AS_OWNER_PATCH_SHA256}" "-DPATCH_72_SHA256=${ZODIAC_AS_VOID_PATCH_SHA256}" "-DPATCH_73_SHA256=${ZODIAC_AS_MARK_PATCH_SHA256}" "-DPATCH_74_SHA256=${ZODIAC_AS_FILLED_PATCH_SHA256}" "-DPATCH_75_SHA256=${ZODIAC_AS_DELEGATE_PATCH_SHA256}" "-DSCRIPT_SHA256=${ZODIAC_APPLY_PATCH_SHA256}" "-DSOURCE_DIR=<SOURCE_DIR>" -P "${ZODIAC_APPLY_PATCH}"
)
FetchContent_Declare(tomlplusplus
URL https://github.com/marzer/tomlplusplus/archive/refs/tags/v3.4.0.tar.gz
URL_HASH SHA256=8517f65938a4faae9ccf8ebb36631a38c1cadfb5efa85d9a72e15b9e97d25155
DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_Declare(doctest
URL https://github.com/doctest/doctest/archive/refs/tags/v2.4.12.tar.gz
URL_HASH SHA256=73381c7aa4dee704bd935609668cf41880ea7f19fa0504a200e13b74999c2d70
DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
# Monocypher 4.0.2 (BSD-2-Clause, or CC0; THIRD_PARTY_LICENSES): Poly1305, BLAKE2b, Argon2id and the reference ChaCha20 behind
# src/core/pack/crypto.cpp. Only src/monocypher.c is compiled, into both core targets (src/core/CMakeLists.txt). The SHA256 was
# taken from the downloaded tarball and checked against the SHA-512 and BLAKE2b sums monocypher.org publishes beside it
# (download/monocypher-4.0.2.tar.gz.sha512 and .blake2b), and the GitHub release asset, the second URL, is the same file.
FetchContent_Declare(monocypher
URL https://monocypher.org/download/monocypher-4.0.2.tar.gz https://github.com/LoupVaillant/Monocypher/releases/download/4.0.2/monocypher-4.0.2.tar.gz
URL_HASH SHA256=38d07179738c0c90677dba3ceb7a7b8496bcfea758ba1a53e803fed30ae0879c
DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
# HACL* packages (Cryspen's distribution of HACL*, the formally verified crypto of INRIA, CMU and Microsoft; MIT, or Apache-2.0;
# THIRD_PARTY_LICENSES), pinned to commit 05c3d8fb321ed65e3db3a6a8b853019e86fb40a2 of github.com/cryspen/hacl-packages: only its
# 4-way AVX2 Poly1305 (src/Hacl_MAC_Poly1305_Simd256.c with the headers of include/ and karamel/include/) is compiled, through
# src/core/pack/poly1305_avx2.c, on x86-64. The SHA256 is of the GitHub archive of that commit, downloaded twice (the archive URL
# and codeload's) with the same hash, and the C file in it is byte for byte the one the GitHub API serves at that commit.
FetchContent_Declare(hacl_packages
URL https://codeload.github.com/cryspen/hacl-packages/tar.gz/05c3d8fb321ed65e3db3a6a8b853019e86fb40a2
URL_HASH SHA256=30d09554dad2adcbd250c58cc369a1a369ef1c60ca8524b4afe4ebee1ca53e7f
DOWNLOAD_EXTRACT_TIMESTAMP TRUE
SOURCE_SUBDIR zodiac-no-cmake-here
)
# SDL 3.4.22 (zlib; its parts by others in THIRD_PARTY_LICENSES): the window, the keyboard and the clipboard behind src/window, and nothing
# else. The SHA-256 is of the release archive, downloaded from both URLs with the same hash.
FetchContent_Declare(sdl3
URL https://github.com/libsdl-org/SDL/releases/download/release-3.4.22/SDL3-3.4.22.tar.gz https://www.libsdl.org/release/SDL3-3.4.22.tar.gz
URL_HASH SHA256=60311d7eb782ba4db8dcf29c01c25e04071973a464a31dd96016dcdbe3ec9427
DOWNLOAD_EXTRACT_TIMESTAMP TRUE
SOURCE_SUBDIR zodiac-no-cmake-here
)
set(DOCTEST_WITH_TESTS OFF CACHE BOOL "" FORCE)
set(DOCTEST_WITH_MAIN_IN_STATIC_LIB ON CACHE BOOL "" FORCE)
set(DOCTEST_NO_INSTALL ON CACHE BOOL "" FORCE)
set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(CMAKE_POLICY_VERSION_MINIMUM 3.10)
FetchContent_MakeAvailable(tomlplusplus doctest)
unset(CMAKE_POLICY_VERSION_MINIMUM)
# The tarball has no CMakeLists.txt, so this only downloads and extracts it.
FetchContent_MakeAvailable(monocypher)
set(ZODIAC_MONOCYPHER_DIR "${monocypher_SOURCE_DIR}/src")
# hacl-packages has a CMakeLists of its own, which builds all of HACL*: SOURCE_SUBDIR names a folder it does not have, so this only
# downloads and extracts it.
FetchContent_MakeAvailable(hacl_packages)
set(ZODIAC_HACL_DIR "${hacl_packages_SOURCE_DIR}")
# SDL's own CMakeLists builds it (target SDL3::SDL3-static), with only its video part switched on: the platform's window driver and the
# dummy driver, which tests use without a display. SOURCE_SUBDIR above only downloads it, so that it can be added here EXCLUDE_FROM_ALL.
# On Linux, X11 and Wayland are loaded when a window opens; their headers are needed to build (CONTRIBUTING.md lists the packages).
FetchContent_MakeAvailable(sdl3)
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_ASSERTIONS disabled CACHE STRING "" FORCE)
foreach(part AUDIO GPU RENDER CAMERA JOYSTICK HAPTIC HIDAPI POWER SENSOR DIALOG TRAY TEST_LIBRARY TESTS EXAMPLES INSTALL OPENGL OPENGLES VULKAN OPENVR KMSDRM OFFSCREEN DBUS IBUS LIBURING LIBUDEV PIPEWIRE XINPUT DIRECTX ASSEMBLY FRIBIDI LIBTHAI RPATH DLOPEN_NOTES X11_XTEST X11_XCURSOR X11_XINPUT X11_XFIXES X11_XRANDR X11_XDBE X11_XSCRNSAVER X11_XSHAPE X11_XSYNC)
set(SDL_${part} OFF CACHE BOOL "" FORCE)
endforeach()
# CMake does not know a linker called ld.lld-18, learns no library folders from it and then misses Debian's /usr/lib/x86_64-linux-gnu, where
# SDL looks for libX11 through CMake; the compiler knows the folder.
set(zodiac_library_path "${CMAKE_LIBRARY_PATH}")
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
execute_process(COMMAND "${CMAKE_C_COMPILER}" -print-file-name=libX11.so OUTPUT_VARIABLE zodiac_x11_library OUTPUT_STRIP_TRAILING_WHITESPACE)
if(IS_ABSOLUTE "${zodiac_x11_library}")
cmake_path(GET zodiac_x11_library PARENT_PATH zodiac_x11_folder)
list(APPEND CMAKE_LIBRARY_PATH "${zodiac_x11_folder}")
endif()
endif()
# Without its report of every option, some 150 lines at each configure.
set(CMAKE_MESSAGE_LOG_LEVEL NOTICE)
add_subdirectory("${sdl3_SOURCE_DIR}" "${sdl3_BINARY_DIR}" EXCLUDE_FROM_ALL)
unset(CMAKE_MESSAGE_LOG_LEVEL)
set(CMAKE_LIBRARY_PATH "${zodiac_library_path}")
# SDL only leaves a window system out when its headers are missing, and no game could open a window there.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
foreach(driver X11 WAYLAND)
get_directory_property(zodiac_has_driver DIRECTORY "${sdl3_SOURCE_DIR}" DEFINITION SDL_VIDEO_DRIVER_${driver})
if(NOT zodiac_has_driver)
message(FATAL_ERROR "SDL cannot be built with its ${driver} part. Install the packages that CONTRIBUTING.md lists for the game's window, for example: sudo apt install pkg-config libx11-dev libxext-dev libwayland-dev libxkbcommon-dev libegl-dev libdecor-0-dev")
endif()
endforeach()
endif()
# SDL_THREAD_SAFETY_ANALYSIS, which SDL sets for clang's analyzer, also leaves out its jump table (SDL_dynapi.h). With the table, the
# environment variable SDL3_DYNAMIC_API could load another library into a game, and every function of SDL would be linked.
target_compile_definitions(SDL3-static PRIVATE SDL_THREAD_SAFETY_ANALYSIS)
target_compile_options(SDL3-static PRIVATE -w)
FetchContent_GetProperties(angelscript_sdk)
if(NOT angelscript_sdk_POPULATED)
FetchContent_MakeAvailable(angelscript_sdk)
endif()
set(AS_SRC "${angelscript_sdk_SOURCE_DIR}/angelscript/source")
set(AS_ADDON "${angelscript_sdk_SOURCE_DIR}/add_on")
file(GLOB AS_CORE_SOURCES "${AS_SRC}/as_*.cpp")
list(FILTER AS_CORE_SOURCES EXCLUDE REGEX "as_callfunc_[a-z0-9_]+\.cpp$")
set(AS_CALLFUNC_SOURCES "${AS_SRC}/as_callfunc_x64_gcc.cpp" "${AS_SRC}/as_callfunc_x64_mingw.cpp")
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64|ARM64)$")
set(AS_CALLFUNC_SOURCES "${AS_SRC}/as_callfunc_arm64.cpp")
if(NOT WIN32)
enable_language(ASM)
if(APPLE)
list(APPEND AS_CALLFUNC_SOURCES "${AS_SRC}/as_callfunc_arm64_xcode.S")
else()
list(APPEND AS_CALLFUNC_SOURCES "${AS_SRC}/as_callfunc_arm64_gcc.S")
endif()
endif()
elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^arm" AND NOT WIN32)
enable_language(ASM)
set(AS_CALLFUNC_SOURCES "${AS_SRC}/as_callfunc_arm.cpp" "${AS_SRC}/as_callfunc_arm_gcc.S")
set_property(SOURCE "${AS_SRC}/as_callfunc_arm_gcc.S" APPEND PROPERTY COMPILE_FLAGS "-Wa,-mimplicit-it=always")
endif()
add_library(angelscript STATIC
${AS_CORE_SOURCES}
"${AS_SRC}/as_callfunc.cpp"
${AS_CALLFUNC_SOURCES}
"${AS_ADDON}/scriptbuilder/scriptbuilder.cpp"
"${AS_ADDON}/scripthelper/scripthelper.cpp"
)
# Users of angelscript see only the headers of the add-ons it holds (scriptbuilder, scripthelper), copied into an include
# directory of their own; the add_on directory itself, with the sample add-ons' headers, is public only on
# angelscript_sample_addons below.
set(AS_ADDON_INCLUDE "${CMAKE_BINARY_DIR}/angelscript_addon_include")
foreach(header scriptbuilder/scriptbuilder.h scripthelper/scripthelper.h)
configure_file("${AS_ADDON}/${header}" "${AS_ADDON_INCLUDE}/${header}" COPYONLY)
endforeach()
target_include_directories(angelscript SYSTEM PUBLIC "${angelscript_sdk_SOURCE_DIR}/angelscript/include" "${AS_ADDON_INCLUDE}")
find_package(Threads REQUIRED)
target_link_libraries(angelscript PUBLIC Threads::Threads)
set_target_properties(angelscript PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_compile_options(angelscript PRIVATE -w)
# AngelScript's number literal scanner for test_script_literals: its private header as_string_util.h (AS_ZODIAC_FROM_CHARS, the test hook).
# ZODIAC_AS_STRTOD_FALLBACK builds the scanner's fallback, strtod_l and strtof_l in the "C" locale, which a toolchain whose C++ library has a
# correctly rounded floating-point from_chars never compiles (Zodiac's Windows toolchain), with the hook that makes the "C" locale handle null.
# Only for testing the fallback (CI builds test_script_literals with it); the default build, the kit and games never set it.
option(ZODIAC_AS_STRTOD_FALLBACK "Build AngelScript's number literal scanner with its strtod_l fallback and test hook (tests only)" OFF)
add_library(angelscript_literal_scanner INTERFACE)
target_include_directories(angelscript_literal_scanner SYSTEM INTERFACE "${AS_SRC}")
target_link_libraries(angelscript_literal_scanner INTERFACE angelscript)
if(ZODIAC_AS_STRTOD_FALLBACK)
set(ZODIAC_AS_FALLBACK_DEFINITIONS AS_ZODIAC_FROM_CHARS=0 AS_ZODIAC_TEST_HOOKS)
target_compile_definitions(angelscript PRIVATE ${ZODIAC_AS_FALLBACK_DEFINITIONS})
target_compile_definitions(angelscript_literal_scanner INTERFACE ${ZODIAC_AS_FALLBACK_DEFINITIONS} ZODIAC_AS_STRTOD_FALLBACK)
endif()
# The sample add-ons Zodiac's string, array<T>, dictionary and maths replace (spec 8.4). Only tests/bench links them, to measure Zodiac's
# types and library against them; games, the core and the kit never get them (test_angelscript_has_no_sample_addons checks every archive
# of lib/release).
add_library(angelscript_sample_addons STATIC
"${AS_ADDON}/scriptstdstring/scriptstdstring.cpp"
"${AS_ADDON}/scriptstdstring/scriptstdstring_utils.cpp"
"${AS_ADDON}/scriptarray/scriptarray.cpp"
"${AS_ADDON}/scriptdictionary/scriptdictionary.cpp"
"${AS_ADDON}/scriptmath/scriptmath.cpp"
)
target_include_directories(angelscript_sample_addons SYSTEM PUBLIC "${AS_ADDON}")
target_link_libraries(angelscript_sample_addons PUBLIC angelscript)
target_compile_options(angelscript_sample_addons PRIVATE -w)
# scriptmath registers float functions by default; Zodiac's maths are double, so the add-on is measured in its double configuration.
target_compile_definitions(angelscript_sample_addons PRIVATE AS_USE_FLOAT=0)
# mimalloc (MIT, THIRD_PARTY_LICENSES), only for the allocator experiment (ZODIAC_BENCH_ALLOCATOR=mimalloc, Task 5c): a static library that
# does not override malloc (MI_OVERRIDE OFF; the C runtime's malloc on MinGW stays the C runtime's), called by name from core/types/heap.hpp,
# the engine's memory functions and bench_types' operator new and delete. Never fetched otherwise.
if(ZODIAC_BENCH_ALLOCATOR STREQUAL "mimalloc")
FetchContent_Declare(mimalloc
URL https://github.com/microsoft/mimalloc/archive/refs/tags/v3.5.3.tar.gz
URL_HASH SHA256=3b4a15153a59905995f7070296ed604bb5ccc00cabb8b93446931aff77224d47
DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
set(MI_OVERRIDE OFF CACHE BOOL "" FORCE)
set(MI_BUILD_SHARED OFF CACHE BOOL "" FORCE)
set(MI_BUILD_STATIC ON CACHE BOOL "" FORCE)
set(MI_BUILD_OBJECT OFF CACHE BOOL "" FORCE)
set(MI_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(MI_INSTALL_TOPLEVEL OFF CACHE BOOL "" FORCE)
# Compiled as C++: mi_new then calls std::get_new_handler and throws std::bad_alloc, as heap.hpp's new_block promises (as C it would abort
# instead, and it defines a weak std::get_new_handler of its own, which collides with libc++'s on a static MinGW link).
set(MI_USE_CXX ON CACHE STRING "" FORCE)
FetchContent_MakeAvailable(mimalloc)
target_compile_options(mimalloc-static PRIVATE -w)
endif()
