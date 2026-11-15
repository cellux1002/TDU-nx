#pragma once

class Server;
class ActionService;

// Ranking:: leaderboard requests (solo challenge scores, multi race ratings).
void RegisterRankingRequests( Server &server, ActionService &actions );
