#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iomanip>
#include <locale>
#include <sstream>
#include <string>
#include <vector>

namespace RedFactionNativeWeapons
{
enum class EStatus
{
    Ready,
    Invalid,
    Unsupported
};

// The caller retains the immutable byte vector for the lifetime of this cursor.
// The first NUL is the native C-string end; an absent NUL gets a synthetic one.
class FCursor
{
public:
    explicit FCursor(const std::vector<uint8_t>& InBytes)
        : Bytes(InBytes), EndOffset(InBytes.size())
    {
        for (size_t Index = 0; Index < Bytes.size(); ++Index)
        {
            if (Bytes[Index] == 0)
            {
                EndOffset = Index;
                break;
            }
        }
    }

    EStatus Status() const { return ParseStatus; }
    const std::string& Error() const { return ParseError; }
    size_t Offset() const { return Position; }
    size_t Line() const { return CurrentLine; }
    bool Good() const { return ParseStatus == EStatus::Ready; }

    bool Try(const char* Literal)
    {
        if (!Good())
        {
            return false;
        }
        SkipTrivia();
        if (Byte(Position) == 0)
        {
            return false;
        }
        const size_t Length = std::strlen(Literal);
        for (size_t Index = 0; Index < Length; ++Index)
        {
            if (Index >= EndOffset - Position
                || Fold(Byte(Position + Index)) != Fold(static_cast<uint8_t>(Literal[Index])))
            {
                return false;
            }
        }
        Position += Length;
        return true;
    }

    bool Require(const char* Literal)
    {
        return Try(Literal) || Fail(std::string("Expected ") + Literal);
    }

    bool String(std::string& Out, size_t Capacity = 255)
    {
        if (!Good())
        {
            return false;
        }
        SkipTrivia();
        if (Byte(Position) != '"')
        {
            return Fail("Expected a string");
        }
        ++Position;
        size_t Scan = Position;
        while (Byte(Scan) != 0 && Byte(Scan) != '\r' && Byte(Scan) != '"')
        {
            ++Scan;
        }
        if (Byte(Scan) != '"')
        {
            return Fail("Expected a string terminator");
        }
        const size_t Length = Scan - Position;
        if (Length >= Capacity)
        {
            return Fail("Not enough storage for parsed C string");
        }
        Out.assign(reinterpret_cast<const char*>(Bytes.data() + Position), Length);
        Position = Scan + 1;
        return true;
    }

    bool Int(int32_t& Out)
    {
        if (!Good())
        {
            return false;
        }
        SkipTrivia();
        const bool Negative = Byte(Position) == '-';
        if (Negative)
        {
            ++Position;
        }
        uint32_t Value = 0;
        bool HasDigit = false;
        if (Byte(Position) == '0' && (Byte(Position + 1) == 'x' || Byte(Position + 1) == 'X'))
        {
            Position += 2;
            for (;;)
            {
                const uint8_t Next = Byte(Position);
                if (Next == 0)
                {
                    // Native strchr(charset, 0) matches its terminator and then
                    // advances beyond the source. Do not invent an EOF value.
                    return Unsupported("Native hexadecimal integer reads beyond C-string end");
                }
                const int Digit = HexDigit(Next);
                if (Digit < 0)
                {
                    break;
                }
                HasDigit = true;
                Value = Value * uint32_t{16} + static_cast<uint32_t>(Digit);
                ++Position;
            }
        }
        else
        {
            while (Byte(Position) >= '0' && Byte(Position) <= '9')
            {
                HasDigit = true;
                Value = Value * uint32_t{10} + static_cast<uint32_t>(Byte(Position) - '0');
                ++Position;
            }
        }
        if (!HasDigit)
        {
            return Fail("Expected an integer");
        }
        Out = SignedBits(Negative ? uint32_t{0} - Value : Value);
        return true;
    }

    bool Number(float& Out)
    {
        if (!Good())
        {
            return false;
        }
        SkipTrivia();
        const bool OuterNegative = Byte(Position) == '-';
        if (OuterNegative)
        {
            ++Position;
        }
        int32_t Integer = 0;
        if (Byte(Position) != '.' && !Int(Integer))
        {
            return false;
        }
        if (Byte(Position) != '.')
        {
            if (OuterNegative)
            {
                Integer = Negate(Integer);
            }
            Out = Binary32(static_cast<double>(Integer));
            return true;
        }
        ++Position;
        float Fraction = 0.0f;
        float Weight = 0.1f;
        while (Byte(Position) >= '0' && Byte(Position) <= '9')
        {
            const int Digit = static_cast<int>(Byte(Position) - '0');
            Fraction = Binary32(static_cast<double>(Digit) * static_cast<double>(Weight)
                + static_cast<double>(Fraction));
            // dbl_630FC0 = 000000a09999b93f, exactly double(0.1f).
            Weight = Binary32(static_cast<double>(Weight) * 0.100000001490116119384765625);
            ++Position;
        }
        if (OuterNegative)
        {
            Integer = Negate(Integer);
            Fraction = -Fraction;
        }
        Out = Binary32(static_cast<double>(Integer) + static_cast<double>(Fraction));
        return true;
    }

    bool Bool(bool& Out)
    {
        if (!Good())
        {
            return false;
        }
        if (Try("true") || Try("yes"))
        {
            Out = true;
            return true;
        }
        if (Try("false") || Try("no"))
        {
            Out = false;
            return true;
        }
        return Fail("Expected a boolean value");
    }

    bool Vector(std::array<float, 3>& Out)
    {
        if (!Require("<") || !Number(Out[0]))
        {
            return false;
        }
        Try(",");
        if (!Number(Out[1]))
        {
            return false;
        }
        Try(",");
        return Number(Out[2]) && Require(">");
    }

    bool Color(std::array<uint8_t, 4>& Out)
    {
        int32_t Red = 0;
        int32_t Green = 0;
        int32_t Blue = 0;
        int32_t Alpha = 0;
        if (!Require("{") || !Int(Red) || !Require(",") || !Int(Green)
            || !Require(",") || !Int(Blue))
        {
            return false;
        }
        if (Try(",") && !Int(Alpha))
        {
            return false;
        }
        // Native color output is written before validating the closing brace.
        Out = {static_cast<uint8_t>(Red), static_cast<uint8_t>(Green),
            static_cast<uint8_t>(Blue), static_cast<uint8_t>(Alpha)};
        return Require("}");
    }

    bool Xstr(std::string& Out, int32_t* OutId = nullptr)
    {
        int32_t LocalizationId = 0;
        if (!Require("XSTR(") || !Int(LocalizationId) || !Require(",")
            || !String(Out, 256) || !Require(")"))
        {
            return false;
        }
        if (OutId != nullptr)
        {
            *OutId = LocalizationId;
        }
        return true;
    }

    bool Flags(const std::vector<std::string>& Names, uint32_t& Out)
    {
        if (!Require("("))
        {
            return false;
        }
        uint32_t Value = 0;
        SkipTrivia();
        while (Byte(Position) != 0 && Byte(Position) != ')')
        {
            const size_t ItemOffset = Position;
            const size_t ItemLine = CurrentLine;
            std::string Name;
            if (!String(Name, 256))
            {
                return false;
            }
            size_t Index = 0;
            for (; Index < Names.size(); ++Index)
            {
                if (Equal(Name, Names[Index]))
                {
                    Value |= uint32_t{1} << (Index & size_t{31});
                    break;
                }
            }
            if (Index == Names.size())
            {
                Position = ItemOffset;
                CurrentLine = ItemLine;
                return Fail("Expected a valid flag name");
            }
            SkipTrivia();
        }
        if (!Require(")"))
        {
            return false;
        }
        Out = Value;
        return true;
    }

    bool Fail(const std::string& Message)
    {
        return SetFailure(EStatus::Invalid, Message);
    }

    bool Unsupported(const std::string& Message)
    {
        return SetFailure(EStatus::Unsupported, Message);
    }

private:
    const std::vector<uint8_t>& Bytes;
    size_t EndOffset = 0;
    size_t Position = 0;
    size_t CurrentLine = 1;
    EStatus ParseStatus = EStatus::Ready;
    std::string ParseError;

    uint8_t Byte(size_t Index) const
    {
        return Index < EndOffset ? Bytes[Index] : uint8_t{0};
    }

    static uint8_t Fold(uint8_t Value)
    {
        return Value >= 'A' && Value <= 'Z'
            ? static_cast<uint8_t>(Value + ('a' - 'A')) : Value;
    }

    static bool Equal(const std::string& Left, const std::string& Right)
    {
        if (Left.size() != Right.size())
        {
            return false;
        }
        for (size_t Index = 0; Index < Left.size(); ++Index)
        {
            if (Fold(static_cast<uint8_t>(Left[Index])) != Fold(static_cast<uint8_t>(Right[Index])))
            {
                return false;
            }
        }
        return true;
    }

    static int HexDigit(uint8_t Value)
    {
        if (Value >= '0' && Value <= '9')
        {
            return static_cast<int>(Value - '0');
        }
        if (Value >= 'a' && Value <= 'f')
        {
            return static_cast<int>(Value - 'a') + 10;
        }
        if (Value >= 'A' && Value <= 'F')
        {
            return static_cast<int>(Value - 'A') + 10;
        }
        return -1;
    }

    static int32_t SignedBits(uint32_t Value)
    {
        int32_t Result = 0;
        static_assert(sizeof(Result) == sizeof(Value), "Native integer width");
        std::memcpy(&Result, &Value, sizeof(Result));
        return Result;
    }

    static int32_t Negate(int32_t Value)
    {
        return SignedBits(uint32_t{0} - static_cast<uint32_t>(Value));
    }

    static float Binary32(double Value)
    {
        const volatile float Stored = static_cast<float>(Value);
        return Stored;
    }

    void SkipTrivia()
    {
        for (;;)
        {
            const uint8_t Next = Byte(Position);
            if (Next == '\r')
            {
                ++CurrentLine;
                ++Position;
            }
            else if (Next == ' ' || (Next >= 9 && Next <= 12))
            {
                ++Position;
            }
            else if (Next == '/' && Byte(Position + 1) == '/')
            {
                Position += 2;
                while (Byte(Position) != 0 && Byte(Position) != '\r')
                {
                    ++Position;
                }
            }
            else if (Next == '/' && Byte(Position + 1) == '*')
            {
                Position += 2;
                while (Byte(Position) != 0
                    && !(Byte(Position) == '*' && Byte(Position + 1) == '/'))
                {
                    if (Byte(Position) == '\r')
                    {
                        ++CurrentLine;
                    }
                    ++Position;
                }
                if (Byte(Position) != 0)
                {
                    Position += 2;
                }
            }
            else
            {
                return;
            }
        }
    }

    bool SetFailure(EStatus NewStatus, const std::string& Message)
    {
        if (Good())
        {
            ParseStatus = NewStatus;
            ParseError = Message + " at byte " + std::to_string(Position)
                + ", line " + std::to_string(CurrentLine);
        }
        return false;
    }
};

inline std::string CanonicalFloat(float Value)
{
    std::ostringstream Stream;
    Stream.imbue(std::locale::classic());
    Stream << std::setprecision(9) << Value;
    return Stream.str();
}

inline std::string Quote(const std::string& Raw)
{
    return std::string("\"") + Raw + "\"";
}
}
