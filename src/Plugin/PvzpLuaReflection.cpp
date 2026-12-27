// Runtime half of the PvZ-Portable Lua reflection bridge.
//
// The generated .inc files contain one descriptor per public game class,
// per public data member and per callable public method. This file owns the
// generic object userdata, live field access, method dispatch, base-class
// casts and the small pvz.reflect browsing API.

#include "Plugin/PvzpLuaReflection.h"

#include "lua.hpp"

#include "LawnApp.h"
#include "Lawn/Board.h"
#include "PvzpLib/DataArray.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_set>
#include <utility>
#include <vector>

#include "Plugin/PvzpLuaReflectionHeaders.inc"

namespace
{
	struct ClassDesc;
	struct FieldDesc
	{
		const char* mName;
		const char* mType;
		const char* mOwner;
		bool mWritable;
		int (*mGet)(lua_State* theLua, void* theObject);
		int (*mSet)(lua_State* theLua, void* theObject);
	};

	struct MethodDesc
	{
		const char* mName;
		const char* mOwner;
		const char* mSignatures;
		int (*mDispatch)(lua_State* theLua, void* theObject);
	};

	struct BaseDesc
	{
		const char* mName;
		void* (*mCast)(void* theObject);
	};

	struct ClassDesc
	{
		const char* mName;
		const FieldDesc* mFields;
		int mFieldCount;
		const MethodDesc* mMethods;
		int mMethodCount;
		const BaseDesc* mBases;
		int mBaseCount;
	};

	template <typename T>
	struct ReflectedType
	{
		static constexpr int id = -1;
	};

#include "Plugin/PvzpLuaReflectionTypes.inc"

	constexpr const char* kObjectMetatable = "pvz.reflect.object";
	constexpr int kMaxConversionDepth = 64;

	struct ReflectedObject
	{
		void* mPointer;
		const ClassDesc* mClass;
	};

	const ClassDesc* FindClassById(int theId);
	const ClassDesc* FindClassByName(const char* theName);

	const char* ClassName(const ClassDesc* theClass)
	{
		return theClass != nullptr && theClass->mName != nullptr ? theClass->mName : "(unknown)";
	}

	void* ConvertPointer(const ClassDesc* theFrom, void* thePointer, const ClassDesc* theTarget, int theDepth = 0)
	{
		if (theFrom == nullptr || thePointer == nullptr || theTarget == nullptr || theDepth > kMaxConversionDepth)
			return nullptr;
		if (theFrom == theTarget)
			return thePointer;
		for (int i = 0; i < theFrom->mBaseCount; ++i)
		{
			const BaseDesc& aBase = theFrom->mBases[i];
			const ClassDesc* aBaseClass = FindClassByName(aBase.mName);
			if (aBaseClass == nullptr || aBase.mCast == nullptr)
				continue;
			void* aBasePointer = aBase.mCast(thePointer);
			void* aResult = ConvertPointer(aBaseClass, aBasePointer, theTarget, theDepth + 1);
			if (aResult != nullptr)
				return aResult;
		}
		return nullptr;
	}

	template <typename T>
	struct IsUniquePtr : std::false_type {};
	template <typename T, typename D>
	struct IsUniquePtr<std::unique_ptr<T, D>> : std::true_type {};

	template <typename T>
	struct IsSharedPtr : std::false_type {};
	template <typename T>
	struct IsSharedPtr<std::shared_ptr<T>> : std::true_type {};

	template <typename T>
	struct IsVector : std::false_type {};
	template <typename T, typename A>
	struct IsVector<std::vector<T, A>> : std::true_type {};

	template <typename T>
	struct IsStdArray : std::false_type {};
	template <typename T, std::size_t N>
	struct IsStdArray<std::array<T, N>> : std::true_type {};

	template <typename T>
	struct IsAtomic : std::false_type {};
	template <typename T>
	struct IsAtomic<std::atomic<T>> : std::true_type {};

	template <typename T>
	struct IsDataArray : std::false_type {};
	template <typename T>
	struct IsDataArray<DataArray<T>> : std::true_type {};

	int PushObject(lua_State* theLua, void* thePointer, int theClassId);

	template <typename T>
	int PushValue(lua_State* theLua, T&& theValue)
	{
		using U = std::remove_cvref_t<T>;
		if constexpr (std::is_same_v<U, bool>)
		{
			lua_pushboolean(theLua, theValue ? 1 : 0);
			return 1;
		}
		else if constexpr (std::is_enum_v<U>)
		{
			lua_pushinteger(theLua, static_cast<lua_Integer>(theValue));
			return 1;
		}
		else if constexpr (std::is_integral_v<U>)
		{
			lua_pushinteger(theLua, static_cast<lua_Integer>(theValue));
			return 1;
		}
		else if constexpr (std::is_floating_point_v<U>)
		{
			lua_pushnumber(theLua, static_cast<lua_Number>(theValue));
			return 1;
		}
		else if constexpr (std::is_same_v<U, std::string> || std::is_same_v<U, std::string_view>)
		{
			lua_pushlstring(theLua, theValue.data(), theValue.size());
			return 1;
		}
		else if constexpr (IsUniquePtr<U>::value || IsSharedPtr<U>::value)
		{
			return PushValue(theLua, theValue.get());
		}
		else if constexpr (IsAtomic<U>::value)
		{
			return PushValue(theLua, theValue.load());
		}
		else if constexpr (IsVector<U>::value)
		{
			lua_createtable(theLua, static_cast<int>(theValue.size()), 0);
			lua_Integer anIndex = 0;
			if constexpr (std::is_same_v<typename U::value_type, bool>)
			{
				for (const bool aValue : theValue)
				{
					PushValue(theLua, aValue);
					lua_rawseti(theLua, -2, ++anIndex);
				}
			}
			else
			{
				for (const auto& aValue : theValue)
				{
					PushValue(theLua, aValue);
					lua_rawseti(theLua, -2, ++anIndex);
				}
			}
			return 1;
		}
		else if constexpr (IsDataArray<U>::value)
		{
			lua_createtable(theLua, static_cast<int>(theValue.mSize), 0);
			lua_Integer anIndex = 0;
			for (auto* anItem : theValue)
			{
				PushValue(theLua, anItem);
				lua_rawseti(theLua, -2, ++anIndex);
			}
			return 1;
		}
		else if constexpr (IsStdArray<U>::value)
		{
			lua_createtable(theLua, static_cast<int>(theValue.size()), 0);
			lua_Integer anIndex = 0;
			for (const auto& aValue : theValue)
			{
				PushValue(theLua, aValue);
				lua_rawseti(theLua, -2, ++anIndex);
			}
			return 1;
		}
		else if constexpr (std::is_array_v<U>)
		{
			lua_createtable(theLua, static_cast<int>(std::extent_v<U>), 0);
			lua_Integer anIndex = 0;
			for (const auto& aValue : theValue)
			{
				PushValue(theLua, aValue);
				lua_rawseti(theLua, -2, ++anIndex);
			}
			return 1;
		}
		else if constexpr (std::is_pointer_v<U>)
		{
			using Pointee = std::remove_cv_t<std::remove_pointer_t<U>>;
			if constexpr (std::is_same_v<Pointee, char>)
			{
				if (theValue == nullptr)
					lua_pushnil(theLua);
				else
					lua_pushstring(theLua, theValue);
				return 1;
			}
			else if constexpr (ReflectedType<Pointee>::id >= 0)
			{
				return PushObject(theLua, const_cast<void*>(static_cast<const void*>(theValue)), ReflectedType<Pointee>::id);
			}
			else
			{
				lua_pushnil(theLua);
				return 1;
			}
		}
		else if constexpr (std::is_class_v<U>)
		{
			if constexpr (ReflectedType<U>::id >= 0)
			{
				return PushObject(theLua, const_cast<void*>(static_cast<const void*>(&theValue)), ReflectedType<U>::id);
			}
			else
			{
				lua_pushnil(theLua);
				return 1;
			}
		}
		else
		{
			lua_pushnil(theLua);
			return 1;
		}
	}

	std::string ReadStdString(lua_State* theLua, int theIndex)
	{
		std::size_t aLength = 0;
		const char* aText = luaL_checklstring(theLua, theIndex, &aLength);
		return std::string(aText, aLength);
	}

	std::string_view ReadStringView(lua_State* theLua, int theIndex)
	{
		std::size_t aLength = 0;
		const char* aText = luaL_checklstring(theLua, theIndex, &aLength);
		return std::string_view(aText, aLength);
	}

	const char* ReadCString(lua_State* theLua, int theIndex)
	{
		if (lua_isnil(theLua, theIndex))
			return nullptr;
		return luaL_checklstring(theLua, theIndex, nullptr);
	}

	ReflectedObject* TestObject(lua_State* theLua, int theIndex)
	{
		return static_cast<ReflectedObject*>(luaL_testudata(theLua, theIndex, kObjectMetatable));
	}

	ReflectedObject* CheckObject(lua_State* theLua, int theIndex)
	{
		ReflectedObject* aObject = TestObject(theLua, theIndex);
		if (aObject == nullptr || aObject->mPointer == nullptr)
			luaL_error(theLua, "reflected game object expected at argument %d", theIndex - 1);
		return aObject;
	}

	void* ConvertObjectPointer(const ReflectedObject* theObject, int theTargetClassId)
	{
		const ClassDesc* aTarget = FindClassById(theTargetClassId);
		return ConvertPointer(theObject->mClass, theObject->mPointer, aTarget);
	}

	bool IsObjectCompatible(lua_State* theLua, int theIndex, int theClassId, bool theAllowNil)
	{
		if (lua_isnil(theLua, theIndex))
			return theAllowNil;
		ReflectedObject* aObject = TestObject(theLua, theIndex);
		if (aObject == nullptr || aObject->mPointer == nullptr)
			return false;
		return ConvertObjectPointer(aObject, theClassId) != nullptr;
	}

	template <typename T>
	T* ReadObject(lua_State* theLua, int theIndex)
	{
		constexpr int aClassId = ReflectedType<T>::id;
		if constexpr (aClassId < 0)
		{
			luaL_error(theLua, "object type is not reflected");
			return nullptr;
		}
		else if (lua_isnil(theLua, theIndex))
		{
			return nullptr;
		}
		ReflectedObject* aObject = CheckObject(theLua, theIndex);
		void* aPointer = ConvertObjectPointer(aObject, aClassId);
		if (aPointer == nullptr)
			luaL_error(theLua, "cannot convert %s to %s", ClassName(aObject->mClass), FindClassById(aClassId)->mName);
		return static_cast<T*>(aPointer);
	}

	template <typename T>
	bool AssignValue(lua_State* theLua, int theIndex, T& theTarget)
	{
		using Raw = std::remove_cvref_t<T>;
		if constexpr (std::is_same_v<Raw, bool>)
		{
			if (!lua_isboolean(theLua, theIndex))
				return false;
			theTarget = lua_toboolean(theLua, theIndex) != 0;
			return true;
		}
		else if constexpr (std::is_enum_v<Raw>)
		{
			int aIsNumber = 0;
			const lua_Integer aValue = lua_tointegerx(theLua, theIndex, &aIsNumber);
			if (aIsNumber == 0)
				return false;
			theTarget = static_cast<Raw>(aValue);
			return true;
		}
		else if constexpr (std::is_integral_v<Raw>)
		{
			int aIsNumber = 0;
			const lua_Integer aValue = lua_tointegerx(theLua, theIndex, &aIsNumber);
			if (aIsNumber == 0)
				return false;
			theTarget = static_cast<Raw>(aValue);
			return true;
		}
		else if constexpr (std::is_floating_point_v<Raw>)
		{
			int aIsNumber = 0;
			const lua_Number aValue = lua_tonumberx(theLua, theIndex, &aIsNumber);
			if (aIsNumber == 0)
				return false;
			theTarget = static_cast<Raw>(aValue);
			return true;
		}
		else if constexpr (std::is_same_v<Raw, std::string>)
		{
			if (!lua_isstring(theLua, theIndex))
				return false;
			std::size_t aLength = 0;
			const char* aText = lua_tolstring(theLua, theIndex, &aLength);
			theTarget.assign(aText, aLength);
			return true;
		}
		else if constexpr (std::is_pointer_v<Raw>)
		{
			using Pointee = std::remove_cv_t<std::remove_pointer_t<Raw>>;
			if constexpr (!std::is_const_v<std::remove_pointer_t<Raw>> && !std::is_same_v<Pointee, char> && ReflectedType<Pointee>::id >= 0)
			{
				if (lua_isnil(theLua, theIndex))
				{
					theTarget = nullptr;
					return true;
				}
				ReflectedObject* aObject = TestObject(theLua, theIndex);
				if (aObject == nullptr || aObject->mPointer == nullptr)
					return false;
				void* aPointer = ConvertObjectPointer(aObject, ReflectedType<Pointee>::id);
				if (aPointer == nullptr)
					return false;
				theTarget = static_cast<Raw>(aPointer);
				return true;
			}
			else
			{
				return false;
			}
		}
		else
		{
			return false;
		}
	}

#include "Plugin/PvzpLuaReflectionData.inc"

	enum class MemberKind
	{
		None,
		Field,
		Method
	};

	struct MemberRef
	{
		MemberKind mKind = MemberKind::None;
		const FieldDesc* mField = nullptr;
		const MethodDesc* mMethod = nullptr;
		void* mPointer = nullptr;
		const ClassDesc* mOwner = nullptr;
	};

	MemberRef ResolveMember(const ClassDesc* theClass, void* thePointer, const char* theName, int theDepth = 0)
	{
		if (theClass == nullptr || thePointer == nullptr || theName == nullptr || theDepth > kMaxConversionDepth)
			return {};
		for (int i = 0; i < theClass->mFieldCount; ++i)
		{
			const FieldDesc& aField = theClass->mFields[i];
			if (std::strcmp(aField.mName, theName) == 0)
				return { MemberKind::Field, &aField, nullptr, thePointer, theClass };
		}
		for (int i = 0; i < theClass->mMethodCount; ++i)
		{
			const MethodDesc& aMethod = theClass->mMethods[i];
			if (std::strcmp(aMethod.mName, theName) == 0)
				return { MemberKind::Method, nullptr, &aMethod, thePointer, theClass };
		}
		for (int i = 0; i < theClass->mBaseCount; ++i)
		{
			const BaseDesc& aBase = theClass->mBases[i];
			const ClassDesc* aBaseClass = FindClassByName(aBase.mName);
			if (aBaseClass == nullptr || aBase.mCast == nullptr)
				continue;
			void* aBasePointer = aBase.mCast(thePointer);
			MemberRef aResult = ResolveMember(aBaseClass, aBasePointer, theName, theDepth + 1);
			if (aResult.mKind != MemberKind::None)
				return aResult;
		}
		return {};
	}

	int PushObject(lua_State* theLua, void* thePointer, int theClassId)
	{
		const ClassDesc* aClass = FindClassById(theClassId);
		if (thePointer == nullptr || aClass == nullptr)
		{
			lua_pushnil(theLua);
			return 1;
		}
		ReflectedObject* aObject = static_cast<ReflectedObject*>(lua_newuserdatauv(theLua, sizeof(ReflectedObject), 0));
		aObject->mPointer = thePointer;
		aObject->mClass = aClass;
		luaL_getmetatable(theLua, kObjectMetatable);
		lua_setmetatable(theLua, -2);
		return 1;
	}

	int LuaObjectToString(lua_State* theLua)
	{
		ReflectedObject* aObject = CheckObject(theLua, 1);
		char aBuffer[160];
		std::snprintf(aBuffer, sizeof(aBuffer), "%s@0x%llx", ClassName(aObject->mClass),
			static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(aObject->mPointer)));
		lua_pushstring(theLua, aBuffer);
		return 1;
	}

	int LuaObjectCall(lua_State* theLua)
	{
		ReflectedObject* aObject = CheckObject(theLua, 1);
		const char* aName = lua_tostring(theLua, lua_upvalueindex(1));
		MemberRef aMember = ResolveMember(aObject->mClass, aObject->mPointer, aName);
		if (aMember.mKind != MemberKind::Method || aMember.mMethod == nullptr)
			return luaL_error(theLua, "method '%s' is not available on %s", aName, ClassName(aObject->mClass));
		return aMember.mMethod->mDispatch(theLua, aMember.mPointer);
	}

	int LuaObjectIndex(lua_State* theLua)
	{
		ReflectedObject* aObject = CheckObject(theLua, 1);
		if (lua_type(theLua, 2) != LUA_TSTRING)
		{
			lua_pushnil(theLua);
			return 1;
		}
		const char* aName = lua_tostring(theLua, 2);
		if (std::strcmp(aName, "__class") == 0)
		{
			lua_pushstring(theLua, ClassName(aObject->mClass));
			return 1;
		}
		if (std::strcmp(aName, "__address") == 0)
		{
			lua_pushinteger(theLua, static_cast<lua_Integer>(reinterpret_cast<std::uintptr_t>(aObject->mPointer)));
			return 1;
		}
		MemberRef aMember = ResolveMember(aObject->mClass, aObject->mPointer, aName);
		if (aMember.mKind == MemberKind::Field && aMember.mField != nullptr && aMember.mField->mGet != nullptr)
			return aMember.mField->mGet(theLua, aMember.mPointer);
		if (aMember.mKind == MemberKind::Method && aMember.mMethod != nullptr)
		{
			lua_pushstring(theLua, aName);
			lua_pushcclosure(theLua, &LuaObjectCall, 1);
			return 1;
		}
		lua_pushnil(theLua);
		return 1;
	}

	int LuaObjectNewIndex(lua_State* theLua)
	{
		ReflectedObject* aObject = CheckObject(theLua, 1);
		if (lua_type(theLua, 2) != LUA_TSTRING)
			return luaL_error(theLua, "field name must be a string");
		const char* aName = lua_tostring(theLua, 2);
		MemberRef aMember = ResolveMember(aObject->mClass, aObject->mPointer, aName);
		if (aMember.mKind == MemberKind::Method)
			return luaL_error(theLua, "'%s' is a method; call it instead of assigning", aName);
		if (aMember.mKind != MemberKind::Field || aMember.mField == nullptr)
			return luaL_error(theLua, "no field '%s' on %s", aName, ClassName(aObject->mClass));
		if (aMember.mField->mSet == nullptr)
			return luaL_error(theLua, "field '%s' on %s is read-only", aName, ClassName(aObject->mClass));
		aMember.mField->mSet(theLua, aMember.mPointer);
		return 0;
	}

	int LuaObjectEqual(lua_State* theLua)
	{
		ReflectedObject* aLeft = TestObject(theLua, 1);
		ReflectedObject* aRight = TestObject(theLua, 2);
		lua_pushboolean(theLua, aLeft != nullptr && aRight != nullptr && aLeft->mPointer == aRight->mPointer);
		return 1;
	}

	int LuaReflectClassNames(lua_State* theLua)
	{
		lua_createtable(theLua, kReflectedClassCount, 0);
		for (int i = 0; i < kReflectedClassCount; ++i)
		{
			lua_pushstring(theLua, kReflectedClasses[i].mName);
			lua_rawseti(theLua, -2, i + 1);
		}
		return 1;
	}

	void PushFieldInfo(lua_State* theLua, const FieldDesc& theField)
	{
		lua_createtable(theLua, 0, 5);
		lua_pushstring(theLua, theField.mName);
		lua_setfield(theLua, -2, "name");
		lua_pushstring(theLua, theField.mType);
		lua_setfield(theLua, -2, "type");
		lua_pushstring(theLua, theField.mOwner);
		lua_setfield(theLua, -2, "owner");
		lua_pushboolean(theLua, theField.mWritable ? 1 : 0);
		lua_setfield(theLua, -2, "writable");
	}

	void PushMethodInfo(lua_State* theLua, const MethodDesc& theMethod)
	{
		lua_createtable(theLua, 0, 4);
		lua_pushstring(theLua, theMethod.mName);
		lua_setfield(theLua, -2, "name");
		lua_pushstring(theLua, theMethod.mOwner);
		lua_setfield(theLua, -2, "owner");
		lua_pushstring(theLua, theMethod.mSignatures);
		lua_setfield(theLua, -2, "signatures");
	}

	void CollectMembers(const ClassDesc* theClass, std::unordered_set<std::string>& theSeen,
		std::vector<const FieldDesc*>& theFields, std::vector<const MethodDesc*>& theMethods)
	{
		if (theClass == nullptr)
			return;
		for (int i = 0; i < theClass->mFieldCount; ++i)
		{
			const FieldDesc& aField = theClass->mFields[i];
			if (theSeen.insert(aField.mName).second)
				theFields.push_back(&aField);
		}
		for (int i = 0; i < theClass->mMethodCount; ++i)
		{
			const MethodDesc& aMethod = theClass->mMethods[i];
			if (theSeen.insert(aMethod.mName).second)
				theMethods.push_back(&aMethod);
		}
		for (int i = 0; i < theClass->mBaseCount; ++i)
		{
			const ClassDesc* aBase = FindClassByName(theClass->mBases[i].mName);
			if (aBase != nullptr)
				CollectMembers(aBase, theSeen, theFields, theMethods);
		}
	}

	int LuaReflectClassInfo(lua_State* theLua)
	{
		const char* aName = luaL_checkstring(theLua, 1);
		const ClassDesc* aClass = FindClassByName(aName);
		if (aClass == nullptr)
		{
			lua_pushnil(theLua);
			return 1;
		}
		std::unordered_set<std::string> aSeen;
		std::vector<const FieldDesc*> aFields;
		std::vector<const MethodDesc*> aMethods;
		CollectMembers(aClass, aSeen, aFields, aMethods);

		lua_createtable(theLua, 0, 7);
		lua_pushstring(theLua, aClass->mName);
		lua_setfield(theLua, -2, "name");
		lua_createtable(theLua, aClass->mBaseCount, 0);
		for (int i = 0; i < aClass->mBaseCount; ++i)
		{
			lua_pushstring(theLua, aClass->mBases[i].mName);
			lua_rawseti(theLua, -2, i + 1);
		}
		lua_setfield(theLua, -2, "bases");
		lua_createtable(theLua, static_cast<int>(aFields.size()), 0);
		for (std::size_t i = 0; i < aFields.size(); ++i)
		{
			PushFieldInfo(theLua, *aFields[i]);
			lua_rawseti(theLua, -2, static_cast<lua_Integer>(i + 1));
		}
		lua_setfield(theLua, -2, "fields");
		lua_createtable(theLua, static_cast<int>(aMethods.size()), 0);
		for (std::size_t i = 0; i < aMethods.size(); ++i)
		{
			PushMethodInfo(theLua, *aMethods[i]);
			lua_rawseti(theLua, -2, static_cast<lua_Integer>(i + 1));
		}
		lua_setfield(theLua, -2, "methods");
		lua_pushinteger(theLua, static_cast<lua_Integer>(aFields.size()));
		lua_setfield(theLua, -2, "field_count");
		lua_pushinteger(theLua, static_cast<lua_Integer>(aMethods.size()));
		lua_setfield(theLua, -2, "method_count");
		return 1;
	}

	int LuaReflectApp(lua_State* theLua)
	{
		if (gLawnApp == nullptr)
		{
			lua_pushnil(theLua);
			return 1;
		}
		return PushObject(theLua, gLawnApp, ReflectedType<::LawnApp>::id);
	}

	int LuaReflectBoard(lua_State* theLua)
	{
		if (gLawnApp == nullptr || gLawnApp->mBoard == nullptr)
		{
			lua_pushnil(theLua);
			return 1;
		}
		return PushObject(theLua, gLawnApp->mBoard, ReflectedType<::Board>::id);
	}

	int LuaReflectClassOf(lua_State* theLua)
	{
		ReflectedObject* aObject = CheckObject(theLua, 1);
		lua_pushstring(theLua, ClassName(aObject->mClass));
		return 1;
	}

	int LuaReflectAddress(lua_State* theLua)
	{
		ReflectedObject* aObject = CheckObject(theLua, 1);
		lua_pushinteger(theLua, static_cast<lua_Integer>(reinterpret_cast<std::uintptr_t>(aObject->mPointer)));
		return 1;
	}

	int LuaReflectIsInstance(lua_State* theLua)
	{
		ReflectedObject* aObject = CheckObject(theLua, 1);
		const char* aName = luaL_checkstring(theLua, 2);
		const ClassDesc* aTarget = FindClassByName(aName);
		lua_pushboolean(theLua, aTarget != nullptr && ConvertPointer(aObject->mClass, aObject->mPointer, aTarget) != nullptr);
		return 1;
	}

	int LuaReflectCast(lua_State* theLua)
	{
		ReflectedObject* aObject = CheckObject(theLua, 1);
		const char* aName = luaL_checkstring(theLua, 2);
		const ClassDesc* aTarget = FindClassByName(aName);
		if (aTarget == nullptr)
		{
			lua_pushnil(theLua);
			lua_pushstring(theLua, "unknown class");
			return 2;
		}
		void* aPointer = ConvertPointer(aObject->mClass, aObject->mPointer, aTarget);
		if (aPointer == nullptr)
		{
			lua_pushnil(theLua);
			lua_pushstring(theLua, "cast is not a base-class conversion");
			return 2;
		}
		return PushObject(theLua, aPointer, aTarget->mName == nullptr ? -1 : static_cast<int>(aTarget - kReflectedClasses));
	}

	int LuaReflectFromAddress(lua_State* theLua)
	{
		const lua_Integer anAddress = luaL_checkinteger(theLua, 1);
		const char* aName = luaL_checkstring(theLua, 2);
		const ClassDesc* aClass = FindClassByName(aName);
		if (anAddress == 0 || aClass == nullptr)
		{
			lua_pushnil(theLua);
			lua_pushstring(theLua, anAddress == 0 ? "null address" : "unknown class");
			return 2;
		}
		return PushObject(theLua, reinterpret_cast<void*>(static_cast<uintptr_t>(anAddress)),
			static_cast<int>(aClass - kReflectedClasses));
	}

	int LuaReflectGet(lua_State* theLua)
	{
		ReflectedObject* aObject = CheckObject(theLua, 1);
		const char* aName = luaL_checkstring(theLua, 2);
		MemberRef aMember = ResolveMember(aObject->mClass, aObject->mPointer, aName);
		if (aMember.mKind != MemberKind::Field || aMember.mField == nullptr)
		{
			lua_pushnil(theLua);
			lua_pushfstring(theLua, "no field '%s' on %s", aName, ClassName(aObject->mClass));
			return 2;
		}
		return aMember.mField->mGet(theLua, aMember.mPointer);
	}

	int LuaReflectSet(lua_State* theLua)
	{
		ReflectedObject* aObject = CheckObject(theLua, 1);
		const char* aName = luaL_checkstring(theLua, 2);
		MemberRef aMember = ResolveMember(aObject->mClass, aObject->mPointer, aName);
		if (aMember.mKind != MemberKind::Field || aMember.mField == nullptr)
		{
			lua_pushboolean(theLua, 0);
			lua_pushfstring(theLua, "no field '%s' on %s", aName, ClassName(aObject->mClass));
			return 2;
		}
		if (aMember.mField->mSet == nullptr)
		{
			lua_pushboolean(theLua, 0);
			lua_pushfstring(theLua, "field '%s' is read-only", aName);
			return 2;
		}
		aMember.mField->mSet(theLua, aMember.mPointer);
		lua_pushboolean(theLua, 1);
		return 1;
	}

	const ClassDesc* FindClassById(int theId)
	{
		if (theId < 0 || theId >= kReflectedClassCount)
			return nullptr;
		return &kReflectedClasses[theId];
	}

	const ClassDesc* FindClassByName(const char* theName)
	{
		if (theName == nullptr)
			return nullptr;
		for (int i = 0; i < kReflectedClassCount; ++i)
		{
			if (std::strcmp(kReflectedClasses[i].mName, theName) == 0)
				return &kReflectedClasses[i];
		}
		return nullptr;
	}
}

namespace PvzpLuaReflection
{
	void Install(lua_State* theLua)
	{
		if (theLua == nullptr)
			return;

		luaL_newmetatable(theLua, kObjectMetatable);
		lua_pushcfunction(theLua, &LuaObjectToString);
		lua_setfield(theLua, -2, "__tostring");
		lua_pushcfunction(theLua, &LuaObjectIndex);
		lua_setfield(theLua, -2, "__index");
		lua_pushcfunction(theLua, &LuaObjectNewIndex);
		lua_setfield(theLua, -2, "__newindex");
		lua_pushcfunction(theLua, &LuaObjectEqual);
		lua_setfield(theLua, -2, "__eq");
		lua_pop(theLua, 1);

		lua_getglobal(theLua, "pvz");
		if (!lua_istable(theLua, -1))
		{
			lua_pop(theLua, 1);
			return;
		}
		lua_newtable(theLua);
		const luaL_Reg aFunctions[] = {
			{ "class_names", &LuaReflectClassNames },
			{ "class_info", &LuaReflectClassInfo },
			{ "app", &LuaReflectApp },
			{ "board", &LuaReflectBoard },
			{ "class_of", &LuaReflectClassOf },
			{ "address", &LuaReflectAddress },
			{ "is_instance", &LuaReflectIsInstance },
			{ "cast", &LuaReflectCast },
			{ "from_address", &LuaReflectFromAddress },
			{ "get", &LuaReflectGet },
			{ "set", &LuaReflectSet },
			{ nullptr, nullptr },
		};
		luaL_setfuncs(theLua, aFunctions, 0);
		lua_setfield(theLua, -2, "reflect");
		lua_pop(theLua, 1);
	}
}
