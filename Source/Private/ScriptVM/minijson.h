/******************************************************************************
 * minijson.h: DAP のメッセージを読み書きするための小さな JSON（docs/vm-debugger-d3.md）
 *
 * DAP（Debug Adapter Protocol）のメッセージは JSON。使うのは文字列・数・真偽・配列・
 * オブジェクトだけで量も少ないので、外部のライブラリは入れずに最小限を自作した。
 *
 *   minijson::Value v = minijson::Parse( text );        // 読む（壊れていたら null の Value）
 *   v["arguments"]["source"]["path"].Str();              // 無いキーは null の Value が返る
 *   minijson::Value o = minijson::Value::Object();       // 作る
 *   o.Set( "seq", 1 ).Set( "type", "response" );
 *   std::string s = o.Dump();                             // 書く
 *
 * 速さより分かりやすさを優先している（オブジェクトはキーと値の組の配列で持つ）。 */
#ifndef __SCRIPTVM_MINIJSON_H__
#define __SCRIPTVM_MINIJSON_H__

#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

namespace minijson {

    class Value {
    public:
        enum class Type { Null, Bool, Number, String, Array, Object };

        Value() = default;
        Value( bool b ) : type_( Type::Bool ), bool_( b ) {}
        Value( int n ) : type_( Type::Number ), number_( n ) {}
        Value( unsigned n ) : type_( Type::Number ), number_( n ) {}
        Value( double n ) : type_( Type::Number ), number_( n ) {}
        Value( const char *s ) : type_( Type::String ), string_( s ) {}
        Value( std::string s ) : type_( Type::String ), string_( std::move( s ) ) {}

        static Value Array() { Value v; v.type_ = Type::Array; return v; }
        static Value Object() { Value v; v.type_ = Type::Object; return v; }

        Type GetType() const { return type_; }
        bool IsNull() const { return type_ == Type::Null; }

        // 型が違う時は、それぞれの「空」の値を返す
        bool Bool() const { return type_ == Type::Bool && bool_; }
        double Num() const { return type_ == Type::Number ? number_ : 0.0; }
        int Int() const { return static_cast<int>( Num() ); }
        const std::string &Str() const { static const std::string empty; return type_ == Type::String ? string_ : empty; }

        // 配列
        std::size_t Size() const { return type_ == Type::Array ? items_.size() : 0; }
        const Value &operator[]( std::size_t i ) const { return i < Size() ? items_[i] : nullValue(); }
        Value &Push( Value v ) { type_ = Type::Array; items_.push_back( std::move( v ) ); return *this; }

        // オブジェクト（無いキーは null の Value）
        const Value &operator[]( const char *key ) const
        {
            if( type_ == Type::Object ) for( const auto &kv : members_ ) if( kv.first == key ) return kv.second;
            return nullValue();
        }
        Value &Set( const std::string &key, Value v )
        {
            type_ = Type::Object;
            for( auto &kv : members_ ) if( kv.first == key ){ kv.second = std::move( v ); return *this; }
            members_.emplace_back( key, std::move( v ) );
            return *this;
        }

        std::string Dump() const { std::string out; dump( out ); return out; }

    private:
        static const Value &nullValue() { static const Value v; return v; }

        void dump( std::string &out ) const
        {
            switch( type_ ){
              case Type::Null:   out += "null"; break;
              case Type::Bool:   out += bool_ ? "true" : "false"; break;
              case Type::Number: {
                  char buf[32];
                  if( number_ == static_cast<double>( static_cast<long long>( number_ ) ) ) std::snprintf( buf, sizeof( buf ), "%lld", static_cast<long long>( number_ ) );
                  else std::snprintf( buf, sizeof( buf ), "%.17g", number_ );
                  out += buf;
                  break;
              }
              case Type::String: dumpString( out, string_ ); break;
              case Type::Array:
                  out += '[';
                  for( std::size_t i = 0; i < items_.size(); ++i ){ if( i ) out += ','; items_[i].dump( out ); }
                  out += ']';
                  break;
              case Type::Object:
                  out += '{';
                  for( std::size_t i = 0; i < members_.size(); ++i ){
                      if( i ) out += ',';
                      dumpString( out, members_[i].first );
                      out += ':';
                      members_[i].second.dump( out );
                  }
                  out += '}';
                  break;
            }
        }

        // 文字列は UTF-8 のまま入れ、" と \ と制御文字だけ逃がす
        static void dumpString( std::string &out, const std::string &s )
        {
            out += '"';
            for( unsigned char c : s ){
                switch( c ){
                  case '"':  out += "\\\""; break;
                  case '\\': out += "\\\\"; break;
                  case '\n': out += "\\n"; break;
                  case '\r': out += "\\r"; break;
                  case '\t': out += "\\t"; break;
                  default:
                      if( c < 0x20 ){ char buf[8]; std::snprintf( buf, sizeof( buf ), "\\u%04x", c ); out += buf; }
                      else out += static_cast<char>( c );
                }
            }
            out += '"';
        }

        friend class Parser;
        Type type_ = Type::Null;
        bool bool_ = false;
        double number_ = 0.0;
        std::string string_;
        std::vector<Value> items_;
        std::vector<std::pair<std::string, Value>> members_;
    };

    //-------- 読む（再帰下降。壊れた JSON は null を返す）
    class Parser {
    public:
        explicit Parser( const std::string &text ) : s_( text ) {}

        bool Parse( Value &out )
        {
            if( !value( out ) ) return false;
            space();
            return pos_ == s_.size();
        }

    private:
        void space() { while( pos_ < s_.size() && ( s_[pos_] == ' ' || s_[pos_] == '\t' || s_[pos_] == '\n' || s_[pos_] == '\r' ) ) ++pos_; }
        bool eat( char c ) { space(); if( pos_ < s_.size() && s_[pos_] == c ){ ++pos_; return true; } return false; }
        bool word( const char *w, std::size_t n ) { if( s_.compare( pos_, n, w ) != 0 ) return false; pos_ += n; return true; }

        bool value( Value &out )
        {
            space();
            if( pos_ >= s_.size() ) return false;
            const char c = s_[pos_];
            if( c == '{' ) return object( out );
            if( c == '[' ) return array( out );
            if( c == '"' ){ std::string str; if( !string( str ) ) return false; out = Value( std::move( str ) ); return true; }
            if( word( "true", 4 ) ){ out = Value( true ); return true; }
            if( word( "false", 5 ) ){ out = Value( false ); return true; }
            if( word( "null", 4 ) ){ out = Value(); return true; }
            return number( out );
        }

        bool number( Value &out )
        {
            const char *begin = s_.c_str() + pos_;
            char *end = nullptr;
            const double d = std::strtod( begin, &end );
            if( end == begin ) return false;
            pos_ += static_cast<std::size_t>( end - begin );
            out = Value( d );
            return true;
        }

        // "\uXXXX" は UTF-8 にして入れる（サロゲートペアも扱う）
        static void appendUtf8( std::string &out, unsigned cp )
        {
            if( cp < 0x80 ) out += static_cast<char>( cp );
            else if( cp < 0x800 ){ out += static_cast<char>( 0xC0 | ( cp >> 6 ) ); out += static_cast<char>( 0x80 | ( cp & 0x3F ) ); }
            else if( cp < 0x10000 ){ out += static_cast<char>( 0xE0 | ( cp >> 12 ) ); out += static_cast<char>( 0x80 | ( ( cp >> 6 ) & 0x3F ) ); out += static_cast<char>( 0x80 | ( cp & 0x3F ) ); }
            else { out += static_cast<char>( 0xF0 | ( cp >> 18 ) ); out += static_cast<char>( 0x80 | ( ( cp >> 12 ) & 0x3F ) ); out += static_cast<char>( 0x80 | ( ( cp >> 6 ) & 0x3F ) ); out += static_cast<char>( 0x80 | ( cp & 0x3F ) ); }
        }

        bool hex4( unsigned &cp )
        {
            if( pos_ + 4 > s_.size() ) return false;
            cp = static_cast<unsigned>( std::strtoul( s_.substr( pos_, 4 ).c_str(), nullptr, 16 ) );
            pos_ += 4;
            return true;
        }

        bool string( std::string &out )
        {
            if( s_[pos_] != '"' ) return false;
            ++pos_;
            while( pos_ < s_.size() ){
                const char c = s_[pos_++];
                if( c == '"' ) return true;
                if( c != '\\' ){ out += c; continue; }
                if( pos_ >= s_.size() ) return false;
                const char e = s_[pos_++];
                switch( e ){
                  case '"': out += '"'; break;
                  case '\\': out += '\\'; break;
                  case '/': out += '/'; break;
                  case 'b': out += '\b'; break;
                  case 'f': out += '\f'; break;
                  case 'n': out += '\n'; break;
                  case 'r': out += '\r'; break;
                  case 't': out += '\t'; break;
                  case 'u': {
                      unsigned cp;
                      if( !hex4( cp ) ) return false;
                      if( cp >= 0xD800 && cp < 0xDC00 && pos_ + 6 <= s_.size() && s_[pos_] == '\\' && s_[pos_ + 1] == 'u' ){
                          pos_ += 2;
                          unsigned lo;
                          if( !hex4( lo ) ) return false;
                          cp = 0x10000 + ( ( cp - 0xD800 ) << 10 ) + ( lo - 0xDC00 );
                      }
                      appendUtf8( out, cp );
                      break;
                  }
                  default: return false;
                }
            }
            return false;
        }

        bool array( Value &out )
        {
            ++pos_;
            out = Value::Array();
            if( eat( ']' ) ) return true;
            for( ;; ){
                Value item;
                if( !value( item ) ) return false;
                out.Push( std::move( item ) );
                if( eat( ']' ) ) return true;
                if( !eat( ',' ) ) return false;
            }
        }

        bool object( Value &out )
        {
            ++pos_;
            out = Value::Object();
            if( eat( '}' ) ) return true;
            for( ;; ){
                space();
                std::string key;
                if( pos_ >= s_.size() || !string( key ) ) return false;
                if( !eat( ':' ) ) return false;
                Value v;
                if( !value( v ) ) return false;
                out.Set( key, std::move( v ) );
                if( eat( '}' ) ) return true;
                if( !eat( ',' ) ) return false;
            }
        }

        const std::string &s_;
        std::size_t pos_ = 0;
    };

    inline Value Parse( const std::string &text )
    {
        Value v;
        Parser p( text );
        return p.Parse( v ) ? v : Value();
    }

}

#endif
