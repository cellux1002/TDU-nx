#pragma once

#include "flash/entities/flash_list.h"
#include "flash/entities/flash_list_parameters.h"

class MngClub;

// Base of the CLUB movie lists
class FlashListClub : public FlashList {
public:
    inline void setOwner( MngClub *pNewOwner ) { pOwner = pNewOwner; }

public:
    FlashListClub();

    void refreshLines();
    inline void resetLines() { reset(); }
    inline void selectHeaderLine() { field18_0x69 = true; }
    inline int32_t getAbsoluteSelectedIndex() const {
        return firstLine + selectedLineIndex;
    }
    inline int32_t getFirstLine() const { return firstLine; }
    inline int32_t getNumLines() const { return numLines; }
    inline bool isOpened() const { return bOpened; }

protected:
    MngClub *pOwner; // +0x9c

protected:
    void setLineCountry( const int32_t lineIndex, const int32_t country );
};

class FlashListClubFriends : public FlashListClub {
public:
    int32_t getListLength() const override;
    void open() override;
    void close() override;
    void update( const int32_t absoluteIndex,
                 const int32_t lineIndex ) override;
    void selectedLineChanged() override;
};

class FlashListClubMembers : public FlashListClub {
public:
    int32_t getListLength() const override;
    void open() override;
    void update( const int32_t absoluteIndex,
                 const int32_t lineIndex ) override;
};

class FlashListClubMemberGames : public FlashListClub {
public:
    FlashListClubMemberGames();

    int32_t getListLength() const override;
    void open() override;
    void update( const int32_t absoluteIndex,
                 const int32_t lineIndex ) override;
    void selectedLineChanged() override;
};

class FlashListClubInterGames : public FlashListClub {
public:
    FlashListClubInterGames();

    int32_t getListLength() const override;
    void open() override;
    void update( const int32_t absoluteIndex,
                 const int32_t lineIndex ) override;
    void selectedLineChanged() override;
};

// Club search preferences ("pref", /ss_menus/prefs/array_para, vtable
// 0xf31150, +0xb8 owner, +0xbc tag)
class ClubListPrefs : public FlashListParameters {
public:
    static constexpr uint32_t kPreferencesTag = 0x70726566; // 'pref'

public:
    inline void setOwner( MngClub *pNewOwner ) { pOwner = pNewOwner; }

public:
    ClubListPrefs();

    int32_t getListLength() const override;
    void open() override;
    void close() override;
    GameParameter *getParameter( const int32_t index ) override;
    const char *applyClick( GameParameter *pParameter,
                            int32_t *pOutCheckBoxState ) override;
    bool isNextStepLine( const int32_t index ) override;
    bool isParameterEditable( GameParameter *pParameter ) override;

private:
    MngClub *pOwner; // +0xb8
    uint32_t tag;    // +0xbc
};
