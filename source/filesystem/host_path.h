#pragma once

#ifdef OTDU_UNIX
std::filesystem::path
ResolvePathInsensitive( const std::filesystem::path &targetPath );
#endif

std::filesystem::path
ResolveHostPathCasing( const std::filesystem::path &targetPath );
