#pragma once

class Server;
class ActionService;
struct Account;
struct RPCCall;

// Database:: (login), Stats:: and Savegame:: requests sent during login.
void RegisterDatabaseRequests( Server &server, ActionService &actions );

// The identity record the client reads from the reply net buffer (login,
// eBay sell / remove / buy)
void AttachIdentityRecord( RPCCall &call, const Account &account );
