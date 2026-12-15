#include "shared.h"
#include "arg_parser.h"

#include "assert.h"
#include "logger.h"

ArgParserRegister &GetArgParserRegister() {
    static ArgParserRegister gArgParserRegister;
    return gArgParserRegister;
}

ArgParserRegister::ArgParserRegister() : registeredParserCount( 0 ) {}

ArgParserRegister::~ArgParserRegister() {}

ArgParserRegister::ParserHandle_t ArgParserRegister::registerParser(
    const char *pArgValue, ArgParserRegister::ParserCallback_t &pParser ) {
    OTDU_ASSERT_FATAL( registeredParserCount < kMaxNumParsers );

    ParserHandle_t parserHandle = registeredParserCount;

    ArgParserEntry &parser = registeredParsers[registeredParserCount];
    parser.Arg = std::string( pArgValue );
    parser.pParser = pParser;

    registeredParserCount++;

    return parserHandle;
}

void ArgParserRegister::parseCmdLineArgs( const char **pCmdLineArgs,
                                          const int32_t cmdLineArgCount ) {
    if ( pCmdLineArgs == nullptr ) {
        return;
    }

    // OTDU_ADDITION: collect every space/tab separated token across all argv
    // entries, then treat "-name" followed by a value token as one option.
    // This handles both "argv = ['-gm', '1']" (nxlink/netloader splits the
    // --args string) and "argv = ['-gm 1']" (a single entry with a space).
    std::vector<std::string> tokens;
    for ( int32_t argIndex = 0; argIndex < cmdLineArgCount; argIndex++ ) {
        const char *pArg = pCmdLineArgs[argIndex];
        if ( pArg == nullptr ) {
            continue;
        }
        while ( *pArg != '\0' ) {
            while ( *pArg == ' ' || *pArg == '\t' ) {
                ++pArg;
            }
            const char *pTokEnd = pArg;
            while ( *pTokEnd != '\0' && *pTokEnd != ' ' &&
                    *pTokEnd != '\t' ) {
                ++pTokEnd;
            }
            if ( pTokEnd != pArg ) {
                tokens.emplace_back( pArg, size_t( pTokEnd - pArg ) );
            }
            pArg = pTokEnd;
        }
    }

    for ( size_t i = 0; i < tokens.size(); ++i ) {
        const std::string &tok = tokens[i];
        if ( tok.size() < 2 || tok[0] != '-' ) {
            continue;
        }
        const std::string name = tok.substr( 1 );
        const ArgParserEntry *pArgParser = findArgParser( name.c_str() );
        if ( pArgParser == nullptr ) {
            OTDU_LOG_WARN( "Unknown cmdline argument '%s'\n", name.c_str() );
            continue;
        }
        // Value is the next token (the original read it after the option
        // name separated by a space).
        std::string value;
        if ( i + 1 < tokens.size() && tokens[i + 1][0] != '-' ) {
            value = tokens[++i];
        }
        pArgParser->pParser( value.c_str() );
    }
}

const ArgParserRegister::ArgParserEntry *
ArgParserRegister::findArgParser( const char *pArgValue ) const {
    if ( registeredParserCount == 0 ) {
        return nullptr;
    }

    std::string argValueString( pArgValue );
    for ( uint32_t parserIdx = 0; parserIdx < registeredParserCount;
          parserIdx++ ) {
        const ArgParserEntry &parser = registeredParsers[parserIdx];
        if ( argValueString.length() > parser.Arg.length() ) {
            continue;
        }

        if ( StringNCmpI( parser.Arg.c_str(), argValueString.c_str(),
                          parser.Arg.length() ) == 0 ) {
            return &parser;
        }
    }

    return nullptr;
}
