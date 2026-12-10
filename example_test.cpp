#include <iostream>
#include <algorithm>

#include "hoytech-cpp/hoytech/assert_zerocopy.h"
#include "build/example.h"


const uint64_t MAX_U64 = std::numeric_limits<uint64_t>::max();


#define verify(condition) do { if (!(condition)) throw hoytech::error(#condition, "  |  ", __FILE__, ":", __LINE__); } while(0)
#define verifyThrow(condition, expected) { \
    bool caught = false; \
    std::string errorMsg; \
    try { condition; } \
    catch (const std::runtime_error &e) { \
        caught = true; \
        errorMsg = e.what(); \
    } \
    if (!caught) throw hoytech::error(#condition, " | expected error, but didn't get one (", expected, ")"); \
    if (errorMsg.find(expected) == std::string::npos) throw hoytech::error(#condition, " | error msg not what we expected: ", errorMsg, " (not ", expected, ")"); \
}



int main() {
    example::environment env;

    verify(system("mkdir -p db/") == 0);
    verify(system("rm -f db/data.mdb") == 0);

    env.open("db/");


    // Populate some records

    {
        auto txn = env.txn_rw();

        env.insert_User(txn, "john", "\x01\x02\x03", 1000); // 1
        env.insert_User(txn, "jane", "\x01\x02\x03", 1001); // 2
        env.insert_User(txn, "jane2", "\x01\x02\x03", 1001); // 3
        env.insert_User(txn, "alice", "\x01\x02\x03", 2000); // 4
        env.insert_User(txn, "bob", "\x01\x02\x03", 1500); // 5
        env.insert_User(txn, "bob2", "\xFF", 1499); // 6
        env.insert_User(txn, "", "", 0); // 7

        txn.commit();
    }

    // Unique constraint

    {
        auto txn = env.txn_rw();
        verifyThrow(env.insert_User(txn, "jane", "", 3000), "unique constraint violated: User.userName");
    }

    // Lookup single record by primary key

    {
        auto txn = env.txn_ro();
        auto view = env.lookup_User(txn, 2);

        verify(view);
        verify(view->primaryKeyId == 2);
        verify(view->userName() == "jane");
        verify(view->passwordHash() == "\x01\x02\x03");
        verify(view->created() == 1001);

        assert_zerocopy(env.lmdb_env.get_internal_map(), view->userName());
    }

    // Lookup single record by index

    {
        auto txn = env.txn_ro();
        auto view = env.lookup_User__userName(txn, "alice");

        verify(view);
        verify(view->primaryKeyId == 4);
        verify(view->userName() == "alice");
        verify(view->passwordHash() == "\x01\x02\x03");
        verify(view->created() == 2000);
    }

    // Lookup single record by index, when there are multiple matches just takes first it finds

    {
        auto txn = env.txn_ro();
        auto view = env.lookup_User__created(txn, 1001);

        verify(view);
        verify(view->created() == 1001);
    }

    // Update record, no index updates

    {
        auto txn = env.txn_rw();
        auto view = env.lookup_User__userName(txn, "alice");
        auto ret = env.update_User(txn, *view, { .passwordHash = "\xDD\xEE" });
        verify(ret != 0);
        txn.commit();
    }

    {
        auto txn = env.txn_rw();
        auto view = env.lookup_User__userName(txn, "alice");

        verify(view);
        verify(view->primaryKeyId == 4);
        verify(view->userName() == "alice");
        verify(view->passwordHash() == "\xDD\xEE");
        verify(view->created() == 2000);
    }

    // Update record, no changes

    {
        auto txn = env.txn_rw();
        auto view = env.lookup_User__userName(txn, "alice");

        auto ret = env.update_User(txn, *view, { .created = 2000 });
        verify(ret == 0);

        txn.commit();
    }

    // Iterate over table

    {
        auto txn = env.txn_ro();

        std::vector<uint64_t> ids;

        env.foreach_User(txn, [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        });

        verify(ids == std::vector<uint64_t>({1, 2, 3, 4, 5, 6, 7}));
    }

    // Iterate over table in reverse

    {
        auto txn = env.txn_ro();

        std::vector<uint64_t> ids;

        env.foreach_User(txn, [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        }, true);

        verify(ids == std::vector<uint64_t>({7, 6, 5, 4, 3, 2, 1}));
    }

    // Iterate over table with starting point

    {
        auto txn = env.txn_ro();

        std::vector<uint64_t> ids;

        env.foreach_User(txn, [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        }, false, 3);

        verify(ids == std::vector<uint64_t>({3, 4, 5, 6, 7}));
    }

    // Iterate over string index

    {
        auto txn = env.txn_ro();

        std::vector<uint64_t> ids;
        uint64_t total;

        env.foreach_User__userName(txn, [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        }, false, std::nullopt, &total);

        verify(ids == std::vector<uint64_t>({4, 5, 6, 2, 3, 1}));
        verify(total == 6);
    }

    // Iterate over string index, start at "bob"

    {
        auto txn = env.txn_ro();

        std::vector<uint64_t> ids;
        uint64_t total;

        env.foreach_User__userName(txn, [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        }, false, "bob", &total);

        verify(ids == std::vector<uint64_t>({5, 6, 2, 3, 1}));
        verify(total == 6); // full index count
    }

    // Iterate over string index, start at "amy", which doesn't exist. It should start with bob

    {
        auto txn = env.txn_ro();

        std::vector<uint64_t> ids;

        env.foreach_User__userName(txn, [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        }, false, "amy");

        verify(ids == std::vector<uint64_t>({5, 6, 2, 3, 1}));
    }

    // Iterate over string index in reverse, start at "carol", which doesn't exist. It should start with bob2

    {
        auto txn = env.txn_ro();

        std::vector<uint64_t> ids;

        env.foreach_User__userName(txn, [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        }, true, "carol");

        verify(ids == std::vector<uint64_t>({6, 5, 4}));
    }

    // Iterate over numeric index

    {
        auto txn = env.txn_ro();

        std::vector<uint64_t> ids;

        env.foreach_User__created(txn, [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        });

        verify(ids == std::vector<uint64_t>({1, 2, 3, 6, 5, 4}));
    }

    // Iterate over numeric index in reverse, start at "5" and stop after "3"

    {
        auto txn = env.txn_ro();

        std::vector<uint64_t> ids;

        env.foreach_User__created(txn, [&](auto &view){
            ids.push_back(view.primaryKeyId);
            if (view.primaryKeyId == 3) return false;
            return true;
        }, true, 1500);

        verify(ids == std::vector<uint64_t>({5, 6, 3}));
    }




    // Update record, update indices

    {
        auto txn = env.txn_rw();
        auto view = env.lookup_User__userName(txn, "alice");
        env.update_User(txn, *view, { .userName = "zoya", .created = 1001, });
        txn.commit();
    }

    {
        auto txn = env.txn_rw();
        auto view = env.lookup_User__userName(txn, "zoya");

        verify(view);
        verify(view->primaryKeyId == 4);
        verify(view->userName() == "zoya");
    }

    {
        auto txn = env.txn_ro();

        std::vector<uint64_t> ids;

        env.foreach_User__userName(txn, [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        });

        verify(ids == std::vector<uint64_t>({5, 6, 2, 3, 1, 4}));
    }

    {
        auto txn = env.txn_ro();

        std::vector<uint64_t> ids;

        env.foreachDup_User__created(txn, 1001, [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        });

        verify(ids == std::vector<uint64_t>({2, 3, 4}));
    }

    {
        auto txn = env.txn_ro();

        std::vector<uint64_t> ids;

        env.foreachKey_User__created(txn, [&](auto id){
            ids.push_back(id);
            return true;
        });

        verify(ids == std::vector<uint64_t>({1000, 1001, 1499, 1500}));
    }



    // Iterate over dup records in created index

    {
        auto txn = env.txn_rw();
        auto view = env.lookup_User(txn, 6);
        env.update_User(txn, *view, { .created = 1001, });
        txn.commit();
    }

    {
        auto txn = env.txn_ro();

        std::vector<uint64_t> ids;
        uint64_t total;

        env.foreachDup_User__created(txn, 1001, [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        }, false, std::nullopt, &total);

        verify(ids == std::vector<uint64_t>({2, 3, 4, 6}));
        verify(total == 4);
    }

    // Iterate over dups in reverse

    {
        auto txn = env.txn_ro();

        std::vector<uint64_t> ids;

        env.foreachDup_User__created(txn, 1001, [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        }, true);

        verify(ids == std::vector<uint64_t>({6, 4, 3, 2}));
    }

    // Iterate over dups with starting point

    {
        auto txn = env.txn_ro();

        std::vector<uint64_t> ids;

        env.foreachDup_User__created(txn, 1001, [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        }, false, 5);

        verify(ids == std::vector<uint64_t>({6}));
    }

    // Iterate over dups with pre-starting point

    {
        auto txn = env.txn_ro();

        std::vector<uint64_t> ids;

        env.foreachDup_User__created(txn, 1001, [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        }, false, 1);

        verify(ids == std::vector<uint64_t>({2, 3, 4, 6}));
    }

    // Iterate over dups in reverse with starting point

    {
        auto txn = env.txn_ro();

        std::vector<uint64_t> ids;

        env.foreachDup_User__created(txn, 1001, [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        }, true, 5);

        verify(ids == std::vector<uint64_t>({4, 3, 2}));
    }

    // Iterate over dups in reverse with starting point, skip

    {
        auto txn = env.txn_ro();

        std::vector<uint64_t> ids;

        env.foreachDup_User__created(txn, 1001, [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        }, true, 500);

        verify(ids == std::vector<uint64_t>({6, 4, 3, 2}));
    }

    // Iterate over dups in reverse with starting point, no records

    {
        auto txn = env.txn_ro();

        std::vector<uint64_t> ids;

        env.foreachDup_User__created(txn, 1001, [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        }, true, 1);

        verify(ids == std::vector<uint64_t>({}));
    }



    // Delete

    {
        auto txn = env.txn_rw();
        env.delete_User(txn, 3);
        env.delete_User(txn, 7);
        txn.commit();
    }

    {
        auto txn = env.txn_ro();

        std::vector<uint64_t> ids;

        env.foreach_User(txn, [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        });

        verify(ids == std::vector<uint64_t>({1, 2, 4, 5, 6}));
    }

    {
        auto txn = env.txn_ro();

        std::vector<uint64_t> ids;

        env.foreach_User__userName(txn, [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        });

        verify(ids == std::vector<uint64_t>({5, 6, 2, 1, 4}));
    }

    {
        auto txn = env.txn_ro();

        std::vector<uint64_t> ids;

        env.foreachDup_User__created(txn, 1001, [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        });

        verify(ids == std::vector<uint64_t>({2, 4, 6}));
    }

    // Iterate over dups in reverse with starting point, no dups at all

    {
        auto txn = env.txn_ro();

        std::vector<uint64_t> ids;

        env.foreachDup_User__created(txn, 1002, [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        }, true, 1);

        verify(ids == std::vector<uint64_t>({}));
    }






    // Computed indices

    {
        auto txn = env.txn_rw();

        env.insert_Person(txn, "John", "john@GMAIL.COM", 20, "user");
        env.insert_Person(txn, "john", "John@Yahoo.Com", 30, "user");
        env.insert_Person(txn, "alice", "alice@gmail.com", 5, "user");
        env.insert_Person(txn, "sam", "sam@gmail.com", 40, "admin");

        txn.commit();
    }

    {
        auto txn = env.txn_ro();
        auto view = env.lookup_Person__emailLC(txn, "john@gmail.com");

        verify(view);
        verify(view->primaryKeyId == 1);
        verify(view->email() == "john@GMAIL.COM");
    }

    {
        auto txn = env.txn_ro();

        std::vector<uint64_t> ids;

        env.foreachDup_Person__fullNameLC(txn, "john", [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        });

        verify(ids == std::vector<uint64_t>({1, 2}));
    }

    {
        auto txn = env.txn_ro();

        std::vector<std::string> ids;

        env.foreachKey_Person__fullNameLC(txn, [&](auto key){
            ids.push_back(std::string(key));
            return true;
        });

        verify(ids == std::vector<std::string>({"alice", "john", "sam"}));
    }

    {
        auto txn = env.txn_ro();

        std::vector<std::string> ids;

        env.foreachKey_Person__fullNameLC(txn, [&](auto key){
            ids.push_back(std::string(key));
            return true;
        }, true);

        verify(ids == std::vector<std::string>({"sam", "john", "alice"}));
    }

    {
        auto txn = env.txn_ro();

        std::vector<std::string> ids;

        env.foreachKey_Person__fullNameLC(txn, [&](auto key){
            ids.push_back(std::string(key));
            return true;
        }, false, "bob");

        verify(ids == std::vector<std::string>({"john", "sam"}));
    }

    {
        auto txn = env.txn_ro();

        std::vector<std::string> ids;

        env.foreachKey_Person__fullNameLC(txn, [&](auto key){
            ids.push_back(std::string(key));
            return true;
        }, false, "john");

        verify(ids == std::vector<std::string>({"john", "sam"}));
    }

    {
        auto txn = env.txn_ro();

        std::vector<std::string> ids;

        env.foreachKey_Person__fullNameLC(txn, [&](auto key){
            ids.push_back(std::string(key));
            return true;
        }, false, "jo");

        verify(ids == std::vector<std::string>({"john", "sam"}));
    }

    {
        auto txn = env.txn_ro();

        std::vector<std::string> ids;

        env.foreachKey_Person__fullNameLC(txn, [&](auto key){
            ids.push_back(std::string(key));
            return true;
        }, true, "mike");

        verify(ids == std::vector<std::string>({"john", "alice"}));
    }

    {
        auto txn = env.txn_ro();

        std::vector<std::string> ids;

        env.foreachKey_Person__fullNameLC(txn, [&](auto key){
            ids.push_back(std::string(key));
            return true;
        }, true, "john");

        verify(ids == std::vector<std::string>({"john", "alice"}));
    }

    {
        auto txn = env.txn_ro();

        std::vector<std::string> ids;

        env.foreachKey_Person__fullNameLC(txn, [&](auto key){
            ids.push_back(std::string(key));
            return true;
        }, true, "jo"); // sorts before "john" so skips john record

        verify(ids == std::vector<std::string>({"alice"}));
    }

    {
        auto txn = env.txn_rw();
        verifyThrow(env.insert_Person(txn, "john", "john@Yahoo.Com", 30, "user"), "unique constraint violated: Person.emailLC");
    }

    // Alice is not indexed because age < 18

    {
        auto txn = env.txn_ro();

        std::vector<uint64_t> ids;

        env.foreach_Person__age(txn, [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        });

        verify(ids == std::vector<uint64_t>({1, 2, 4}));
    }

    // Sam is not indexed because role is admin

    {
        auto txn = env.txn_ro();

        std::vector<uint64_t> ids;

        env.foreach_Person__role(txn, [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        });

        verify(ids == std::vector<uint64_t>({1, 2, 3}));
    }



    // Multi indices

    {
        auto txn = env.txn_rw();

        env.insert_Phrase(txn, "the quick brown"); // 1
        env.insert_Phrase(txn, "fox jumped over"); // 2
        env.insert_Phrase(txn, "a quick but lazy"); // 3
        env.insert_Phrase(txn, "dog"); // 4
        env.insert_Phrase(txn, "one more quick"); // 5

        txn.commit();
    }

    {
        auto txn = env.txn_ro();

        std::vector<uint64_t> ids;

        env.foreachDup_Phrase__splitWords(txn, "quick", [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        });

        verify(ids == std::vector<uint64_t>({1, 3, 5}));
    }

    {
        auto txn = env.txn_ro();

        auto view = env.lookup_Phrase(txn, 2);

        auto indices = env.getIndices_Phrase(*view);

        verify(indices.splitWords == std::vector<std::string>({ "fox", "jumped", "over" }));
    }

    {
        auto txn = env.txn_rw();
        env.delete_Phrase(txn, 3);
        txn.commit();
    }

    {
        auto txn = env.txn_ro();

        std::vector<uint64_t> ids;

        env.foreachDup_Phrase__splitWords(txn, "quick", [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        });

        verify(ids == std::vector<uint64_t>({1, 5}));
    }






    // Custom primary key

    {
        auto txn = env.txn_rw();

        env.insert_SomeRecord(txn, 53, "b");
        env.insert_SomeRecord(txn, 99, "f");
        env.insert_SomeRecord(txn, 70, "d");
        env.insert_SomeRecord(txn, 60, "c");
        env.insert_SomeRecord(txn, 75, "e");
        env.insert_SomeRecord(txn, 50, "a");
        verifyThrow(env.insert_SomeRecord(txn, 50, "a"), "duplicate insert into SomeRecord");

        txn.commit();
    }

    // Iterate over table

    {
        auto txn = env.txn_ro();

        std::vector<uint64_t> ids;

        env.foreach_SomeRecord(txn, [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        });

        verify(ids == std::vector<uint64_t>({50, 53, 60, 70, 75, 99}));
    }

    // Iterate over table with starting point

    {
        auto txn = env.txn_ro();

        std::vector<uint64_t> ids;

        env.foreach_SomeRecord(txn, [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        }, false, 60);

        verify(ids == std::vector<uint64_t>({60, 70, 75, 99}));
    }

    // Iterate over table with starting point, skip

    {
        auto txn = env.txn_ro();

        std::vector<uint64_t> ids;

        env.foreach_SomeRecord(txn, [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        }, false, 61);

        verify(ids == std::vector<uint64_t>({70, 75, 99}));
    }

    // Iterate over table in reverse with starting point

    {
        auto txn = env.txn_ro();

        std::vector<uint64_t> ids;

        env.foreach_SomeRecord(txn, [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        }, true, 60);

        verify(ids == std::vector<uint64_t>({60, 53, 50}));
    }

    // Iterate over table in reverse with starting point, skip

    {
        auto txn = env.txn_ro();

        std::vector<uint64_t> ids;

        env.foreach_SomeRecord(txn, [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        }, true, 61);

        verify(ids == std::vector<uint64_t>({60, 53, 50}));
    }

    // Iterate over table in reverse with starting point, skip

    {
        auto txn = env.txn_ro();

        std::vector<uint64_t> ids;

        env.foreach_SomeRecord(txn, [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        }, true, 100);

        verify(ids == std::vector<uint64_t>({99, 75, 70, 60, 53, 50}));
    }




    // Multi records

    {
        auto txn = env.txn_rw();

        env.insert_MultiRecs(txn, { "hello", "world" }, { "\xFF\xEE", "\xF5\xF5" }, { 3, 4 }); // 1

        {
            std::vector<std::string> strs = { "goodbye", "world" };
            env.insert_MultiRecs(txn, env.views(strs), { "\xF5\xF5" }, { 4, 5, 6 }); // 2
        }

        txn.commit();
    }

    {
        auto txn = env.txn_ro();

        auto view = env.lookup_MultiRecs(txn, 1);

        verify(view);
        verify(view->strs().size() == 2);
        verify(view->strs()[0] == "hello");
        verify(view->strs()[1] == "world");

        assert_zerocopy(env.lmdb_env.get_internal_map(), view->strs()[0]);
    }

    // Iterate over string index

    {
        auto txn = env.txn_ro();

        std::vector<uint64_t> ids;
        uint64_t total;

        env.foreach_MultiRecs__strs(txn, [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        }, false, std::nullopt, &total);

        verify(ids == std::vector<uint64_t>({2, 1, 1, 2}));
        verify(total == 4);
    }

    // Iterate over dups

    {
        auto txn = env.txn_ro();

        std::vector<uint64_t> ids;
        uint64_t total;

        env.foreachDup_MultiRecs__strs(txn, "world", [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        }, false, std::nullopt, &total);

        verify(ids == std::vector<uint64_t>({1, 2}));
        verify(total == 2);
    }

    {
        auto txn = env.txn_ro();

        std::vector<uint64_t> ids;

        env.foreachDup_MultiRecs__strs(txn, "goodbye", [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        });

        verify(ids == std::vector<uint64_t>({2}));
    }

    {
        auto txn = env.txn_ro();

        std::vector<uint64_t> ids;

        env.foreachDup_MultiRecs__ubytesField(txn, "\xF5\xF5", [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        });

        verify(ids == std::vector<uint64_t>({1, 2}));
    }

    {
        auto txn = env.txn_ro();

        std::vector<uint64_t> ids;

        env.foreachDup_MultiRecs__ints(txn, 4, [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        });

        verify(ids == std::vector<uint64_t>({1, 2}));
    }
 
    {
        auto txn = env.txn_rw();
        env.delete_MultiRecs(txn, 1);
        txn.commit();
    }

    {
        auto txn = env.txn_ro();

        std::vector<uint64_t> ids;

        env.foreachDup_MultiRecs__strs(txn, "world", [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        });

        verify(ids == std::vector<uint64_t>({2}));
    }



    {
        auto txn = env.txn_rw();

        env.insert_NullIndices(txn, "", 0); // 1
        env.insert_NullIndices(txn, "a", 1); // 2

        txn.commit();
    }

    // Iterate over int index with 0s

    {
        auto txn = env.txn_ro();

        std::vector<uint64_t> ids;
        uint64_t total;

        env.foreach_NullIndices__created(txn, [&](auto &view){
            //std::cout << view.primaryKeyId << ": " << view._str() << std::endl;
            ids.push_back(view.primaryKeyId);
            return true;
        }, false, std::nullopt, &total);

        verify(ids == std::vector<uint64_t>({1, 2}));
        verify(total == 2);
    }



    {
        auto txn = env.txn_rw();

        env.insert_CustomComp(txn, "bbbb", 1001); // 1
        env.insert_CustomComp(txn, "aaaa", 1234);
        env.insert_CustomComp(txn, "bbbb", 1000); // 3
        env.insert_CustomComp(txn, "bbbb", 1050); // 4
        env.insert_CustomComp(txn, "aaaa", 1234);
        env.insert_CustomComp(txn, "bbbb", 1002); // 6
        env.insert_CustomComp(txn, "bbbb", 997); // 7
        env.insert_CustomComp(txn, "bbbb", 999); // 8
        env.insert_CustomComp(txn, "cccc", 1234);

        txn.commit();
    }

    {
        auto txn = env.txn_ro();

        std::vector<uint64_t> ids;

        env.foreach_CustomComp__descByCreated(txn, [&](auto &view, std::string_view indexKey){
            ParsedKey_StringUint64 parsedKey(indexKey);
            if (view.primaryKeyId == 6) verify(parsedKey.n == 1002);
            if (parsedKey.s != "bbbb") return false;
            ids.push_back(view.primaryKeyId);
            return true;
        }, false, makeKey_StringUint64("bbbb", 0));

        verify(ids == std::vector<uint64_t>({7, 8, 3, 1, 6, 4}));
    }



    {
        auto txn = env.txn_rw();

        auto check = [&](std::string_view k, uint64_t v, bool reverse, std::vector<uint64_t> expected){
            std::vector<uint64_t> ids;

            env.generic_foreachFull(txn, env.dbi_SimpleDups__stuff, k, lmdb::to_sv<uint64_t>(v), [&](auto k, auto v) {
                uint64_t primaryKeyId = lmdb::from_sv<uint64_t>(v);
                ids.push_back(primaryKeyId);
                return true;
            }, reverse);

            if (ids != expected) {
                std::cout << "Expected: ";
                for (auto i : expected) std::cout << i << ", ";
                std::cout << std::endl;

                std::cout << "Got:      ";
                for (auto i : ids) std::cout << i << ", ";
                std::cout << std::endl;

                verify(ids == expected);
            }
        };

        env.insert_SimpleDups(txn, "AAAA"); // 1
        env.insert_SimpleDups(txn, "HHHH"); // 2
        env.insert_SimpleDups(txn, "HHHH"); // 3
        env.insert_SimpleDups(txn, "HHHH"); // 4
        env.insert_SimpleDups(txn, "AAAA"); // 5
        env.insert_SimpleDups(txn, "ZZZZ"); // 6
        env.insert_SimpleDups(txn, "HHHH"); // 7
        env.insert_SimpleDups(txn, "HHHH"); // 8
        env.insert_SimpleDups(txn, "HHHH"); // 9
        env.insert_SimpleDups(txn, "ZZZZ"); // 10

        check("HHHH", 1, false, {2, 3, 4, 7, 8, 9, 6, 10});
        check("HHHH", 4, false, {4, 7, 8, 9, 6, 10});
        check("HHHH", 5, false, {7, 8, 9, 6, 10});
        check("HHHH", 9, false, {9, 6, 10});
        check("HHHH", 5000, false, {6, 10});
        check("HHHH", MAX_U64, false, {6, 10});

        check(std::string(4, '\x00'), 0, false, {1, 5, 2, 3, 4, 7, 8, 9, 6, 10});
        check(std::string(4, '\x00'), MAX_U64, false, {1, 5, 2, 3, 4, 7, 8, 9, 6, 10});
        check("AAAA", 0, false, {1, 5, 2, 3, 4, 7, 8, 9, 6, 10});
        check("AAAA", 5, false, {5, 2, 3, 4, 7, 8, 9, 6, 10});
        check("AAAA", 4, false, {5, 2, 3, 4, 7, 8, 9, 6, 10});
        check("AAAA", 4000, false, {2, 3, 4, 7, 8, 9, 6, 10});
        check("AAAA", MAX_U64, false, {2, 3, 4, 7, 8, 9, 6, 10});

        check("DDDD", 1000, false, {2, 3, 4, 7, 8, 9, 6, 10});

        check("QQQQ", 100, false, {6, 10});
        check("ZZZZ", 0, false, {6, 10});
        check("ZZZZ", 6, false, {6, 10});
        check("ZZZZ", 8, false, {10});
        check("ZZZZ", 10, false, {10});
        check("ZZZZ", 11, false, {});
        check("ZZZZZ", 0, false, {});

        // reverse

        check("HHHH", 7, true, {7, 4, 3, 2, 5, 1});
        check("HHHH", 2, true, {2, 5, 1});
        check("HHHH", 5, true, {4, 3, 2, 5, 1});
        check("HHHH", 5000, true, {9, 8, 7, 4, 3, 2, 5, 1});
        check("HHHH", MAX_U64, true, {9, 8, 7, 4, 3, 2, 5, 1});
        check("HHHH", 1, true, {5, 1});
        check("HHHH", 0, true, {5, 1});

        check("ZZZZ", MAX_U64, true, {10, 6, 9, 8, 7, 4, 3, 2, 5, 1});
        check(std::string(4, '\xFF'), MAX_U64, true, {10, 6, 9, 8, 7, 4, 3, 2, 5, 1});
        check(std::string(4, '\xFF'), 0, true, {10, 6, 9, 8, 7, 4, 3, 2, 5, 1});
        check("ZZZZ", 1000, true, {10, 6, 9, 8, 7, 4, 3, 2, 5, 1});
        check("ZZZZ", 10, true, {10, 6, 9, 8, 7, 4, 3, 2, 5, 1});
        check("ZZZZ", 9, true, {6, 9, 8, 7, 4, 3, 2, 5, 1});
        check("ZZZZ", 6, true, {6, 9, 8, 7, 4, 3, 2, 5, 1});
        check("ZZZZ", 5, true, {9, 8, 7, 4, 3, 2, 5, 1});
        check("QQQQ", 100, true, {9, 8, 7, 4, 3, 2, 5, 1});

        check("DDDD", 1000, true, {5, 1});
        check("DDDD", 1, true, {5, 1});
        check("AAAA", MAX_U64, true, {5, 1});
        check("AAAA", 1000, true, {5, 1});
        check("AAAA", 6, true, {5, 1});
        check("AAAA", 5, true, {5, 1});
        check("AAAA", 4, true, {1});
        check("AAAA", 1, true, {1});
        check("AAAA", 0, true, {});
        check("AAA", MAX_U64, true, {});


        txn.abort();
    }




    {
        auto txn = env.txn_rw();

        env.insert_MyOpaqueTable(txn, 2, "A\x07\x20");
        env.insert_MyOpaqueTable(txn, 1, "CC\x20");
        env.insert_MyOpaqueTable(txn, 3, "BB\x21");
        env.insert_MyOpaqueTable(txn, 5, "DD\x22\x05\x06\x07");
        env.insert_MyOpaqueTable(txn, 9, "BB\x23\x07\x08\x09");
        env.insert_MyOpaqueTable(txn, 8, "DD\x23");

        verifyThrow(env.insert_MyOpaqueTable(txn, 1, "AA\x20"), "duplicate insert into");

        env.delete_MyOpaqueTable(txn, 3);

        txn.commit();
    }

    {
        auto txn = env.txn_ro();
        auto view = env.lookup_MyOpaqueTable(txn, 5);

        verify(view);
        verify(view->primaryKeyId == 5);
        verify(view->buf == "DD\x22\x05\x06\x07");

        assert_zerocopy(env.lmdb_env.get_internal_map(), view->buf);
    }

    {
        auto txn = env.txn_ro();

        std::vector<uint64_t> ids;

        env.foreach_MyOpaqueTable__someStr(txn, [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        });

        verify(ids == std::vector<uint64_t>({2, 9, 1, 5, 8}));
    }

    {
        auto txn = env.txn_ro();

        std::vector<uint64_t> ids;

        env.foreach_MyOpaqueTable__someInt(txn, [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        }, true, 0x22);

        verify(ids == std::vector<uint64_t>({5, 2, 1}));
    }

    {
        auto txn = env.txn_ro();

        std::vector<uint64_t> ids;

        env.foreachDup_MyOpaqueTable__someStrsMulti(txn, "\x07", [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        });

        verify(ids == std::vector<uint64_t>({5, 9}));
    }




    {
        auto txn = env.txn_rw();

        env.insert_MyOpaqueTableAutoPrimary(txn, "1111");
        env.insert_MyOpaqueTableAutoPrimary(txn, "2222");
        env.insert_MyOpaqueTableAutoPrimary(txn, "3333");
        env.insert_MyOpaqueTableAutoPrimary(txn, "4444");

        env.delete_MyOpaqueTableAutoPrimary(txn, 2);

        txn.commit();
    }

    {
        auto txn = env.txn_ro();

        std::vector<uint64_t> ids;

        env.foreach_MyOpaqueTableAutoPrimary(txn, [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        });

        verify(ids == std::vector<uint64_t>({1, 3, 4}));
    }

    {
        auto txn = env.txn_ro();
        auto view = env.lookup_MyOpaqueTableAutoPrimary(txn, 3);

        verify(view);
        verify(view->primaryKeyId == 3);
        verify(view->buf == "3333");

        assert_zerocopy(env.lmdb_env.get_internal_map(), view->buf);
    }

    // Records with default values are not indexed (integers)

    {
        auto txn = env.txn_rw();

        env.insert_MyNewTable(txn, 1, 123);
        env.insert_MyNewTable(txn, 2, 0);
        env.insert_MyNewTable(txn, 3, 123);
        env.insert_MyNewTable(txn, 4, 329);

        std::vector<uint64_t> ids;

        env.foreach_MyNewTable__finished(txn, [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        });

        verify(ids == std::vector<uint64_t>({1, 3, 4}));

        txn.abort();
    }

    // Records with default values are not indexed (strings)

    {
        auto txn = env.txn_rw();

        env.insert_MyNewTable2(txn, 1, "hello");
        env.insert_MyNewTable2(txn, 2, "world");
        env.insert_MyNewTable2(txn, 3, "");
        env.insert_MyNewTable2(txn, 4, "hello");

        std::vector<uint64_t> ids;

        env.foreach_MyNewTable2__someStr(txn, [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        });

        verify(ids == std::vector<uint64_t>({1, 4, 2}));

        txn.abort();
    }

    // Dup handling in with reverse+starting point

    {
        auto txn = env.txn_rw();

        env.insert_MyNewTable(txn, 1, 123);
        env.insert_MyNewTable(txn, 2, 19823);
        env.insert_MyNewTable(txn, 3, 123);
        env.insert_MyNewTable(txn, 4, 329);

        std::vector<uint64_t> ids;

        env.foreach_MyNewTable__finished(txn, [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        }, true, MAX_U64);

        verify(ids == std::vector<uint64_t>({2, 4, 3, 1}));

        txn.abort();
    }

    {
        auto txn = env.txn_rw();

        env.insert_MyNewTable(txn, 1, 123);
        env.insert_MyNewTable(txn, 2, 19823);
        env.insert_MyNewTable(txn, 3, 123);
        env.insert_MyNewTable(txn, 4, MAX_U64);
        env.insert_MyNewTable(txn, 5, MAX_U64);
        env.insert_MyNewTable(txn, 6, MAX_U64);
        env.insert_MyNewTable(txn, 7, MAX_U64);
        env.insert_MyNewTable(txn, 8, 329);

        std::vector<uint64_t> ids;

        env.foreach_MyNewTable__finished(txn, [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        }, true, MAX_U64);

        verify(ids == std::vector<uint64_t>({7, 6, 5, 4, 2, 8, 3, 1}));

        txn.abort();
    }


    // Iteration edge cases

    {
        auto txn = env.txn_ro();

        // Iterate over table with starting point above all records

        {
            std::vector<uint64_t> ids;

            env.foreach_SomeRecord(txn, [&](auto &view){
                ids.push_back(view.primaryKeyId);
                return true;
            }, false, 1000);

            verify(ids == std::vector<uint64_t>({}));
        }

        // Iterate over table with starting point below all records

        {
            std::vector<uint64_t> ids;

            env.foreach_SomeRecord(txn, [&](auto &view){
                ids.push_back(view.primaryKeyId);
                return true;
            }, false, 10);

            verify(ids == std::vector<uint64_t>({50, 53, 60, 70, 75, 99}));
        }

        // Iterate over table in reverse with starting point below all records

        {
            std::vector<uint64_t> ids;

            env.foreach_SomeRecord(txn, [&](auto &view){
                ids.push_back(view.primaryKeyId);
                return true;
            }, true, 10);

            verify(ids == std::vector<uint64_t>({}));
        }

        // Iterate over index keys with starting point above all records

        {
            std::vector<std::string> ids;

            env.foreachKey_Person__fullNameLC(txn, [&](auto key){
                ids.push_back(std::string(key));
                return true;
            }, false, "zzzz");

            verify(ids == std::vector<std::string>({}));
        }

        // Iterate over index keys in reverse with starting point above all records

        {
            std::vector<std::string> ids;

            env.foreachKey_Person__fullNameLC(txn, [&](auto key){
                ids.push_back(std::string(key));
                return true;
            }, true, "zzzz");

            verify(ids == std::vector<std::string>({"sam", "john", "alice"}));
        }

        // Iterate over index keys in reverse with starting point below all records

        {
            std::vector<std::string> ids;

            env.foreachKey_Person__fullNameLC(txn, [&](auto key){
                ids.push_back(std::string(key));
                return true;
            }, true, "aaa");

            verify(ids == std::vector<std::string>({}));
        }
    }

    // Iterate over index with starting point

    {
        auto txn = env.txn_rw();

        env.insert_MyNewTable(txn, 1, 123);
        env.insert_MyNewTable(txn, 2, 19823);
        env.insert_MyNewTable(txn, 3, 123);
        env.insert_MyNewTable(txn, 4, MAX_U64);
        env.insert_MyNewTable(txn, 5, MAX_U64);
        env.insert_MyNewTable(txn, 6, MAX_U64);
        env.insert_MyNewTable(txn, 7, MAX_U64);
        env.insert_MyNewTable(txn, 8, 329);

        auto checkIndex = [&](bool reverse, std::optional<uint64_t> startKey, std::vector<uint64_t> expected){
            std::vector<uint64_t> ids;

            env.foreach_MyNewTable__finished(txn, [&](auto &view){
                ids.push_back(view.primaryKeyId);
                return true;
            }, reverse, startKey);

            verify(ids == expected);
        };

        checkIndex(false, std::nullopt, {1, 3, 8, 2, 4, 5, 6, 7});
        checkIndex(true, std::nullopt, {7, 6, 5, 4, 2, 8, 3, 1});

        // Starting point below all records

        checkIndex(false, 1, {1, 3, 8, 2, 4, 5, 6, 7});
        checkIndex(true, 1, {});

        // Starting point between records

        checkIndex(false, 200, {8, 2, 4, 5, 6, 7});
        checkIndex(true, 200, {3, 1});

        // Starting point exactly matches records with dups

        checkIndex(false, MAX_U64, {4, 5, 6, 7});
        checkIndex(true, MAX_U64, {7, 6, 5, 4, 2, 8, 3, 1});

        {
            std::vector<uint64_t> ids;
            uint64_t count = 0;

            env.foreach_MyNewTable__finished(txn, [&](auto &view){
                ids.push_back(view.primaryKeyId);
                return true;
            }, true, MAX_U64, &count);

            verify(ids == std::vector<uint64_t>({7, 6, 5, 4, 2, 8, 3, 1}));
            verify(count == 8);
        }

        txn.abort();
    }

    // Iterate over index with starting point above all records

    {
        auto txn = env.txn_rw();

        env.insert_MyNewTable(txn, 1, 10);
        env.insert_MyNewTable(txn, 2, 20);
        env.insert_MyNewTable(txn, 3, 30);

        auto checkIndex = [&](bool reverse, std::optional<uint64_t> startKey, std::vector<uint64_t> expected){
            std::vector<uint64_t> ids;

            env.foreach_MyNewTable__finished(txn, [&](auto &view){
                ids.push_back(view.primaryKeyId);
                return true;
            }, reverse, startKey);

            verify(ids == expected);
        };

        checkIndex(false, 99, {});
        checkIndex(true, 99, {3, 2, 1});

        txn.abort();
    }

    // Iterate over empty table and index

    {
        auto txn = env.txn_ro();

        std::vector<uint64_t> ids;

        env.foreach_MyNewTable(txn, [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        });

        verify(ids == std::vector<uint64_t>({}));

        ids.clear();

        env.foreach_MyNewTable(txn, [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        }, true);

        verify(ids == std::vector<uint64_t>({}));

        ids.clear();

        env.foreach_MyNewTable__finished(txn, [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        });

        verify(ids == std::vector<uint64_t>({}));

        ids.clear();

        env.foreach_MyNewTable__finished(txn, [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        }, true);

        verify(ids == std::vector<uint64_t>({}));

        ids.clear();

        env.foreach_MyNewTable__finished(txn, [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        }, false, 1);

        verify(ids == std::vector<uint64_t>({}));

        ids.clear();

        env.foreach_MyNewTable__finished(txn, [&](auto &view){
            ids.push_back(view.primaryKeyId);
            return true;
        }, true, 1);

        verify(ids == std::vector<uint64_t>({}));
    }

    // Iterate over custom comparator index in reverse with starting point

    {
        auto txn = env.txn_ro();

        auto check = [&](std::string_view startKey, std::vector<uint64_t> expected){
            std::vector<uint64_t> ids;

            env.foreach_CustomComp__descByCreated(txn, [&](auto &view){
                ids.push_back(view.primaryKeyId);
                return true;
            }, true, startKey);

            verify(ids == expected);
        };

        // Starting point exactly matches a key

        check(makeKey_StringUint64("bbbb", 1001), {1, 3, 8, 7, 5, 2});
        check(makeKey_StringUint64("aaaa", 1234), {5, 2});

        // Starting point between keys

        check(makeKey_StringUint64("bbbb", 0), {5, 2});
        check(makeKey_StringUint64("cccc", 0), {4, 6, 1, 3, 8, 7, 5, 2});

        // Starting point above all records

        check(makeKey_StringUint64("dddd", 0), {9, 4, 6, 1, 3, 8, 7, 5, 2});
    }

    // Iterate over dups with starting point

    {
        auto txn = env.txn_rw();

        env.insert_MyNewTable(txn, 1, 123);
        env.insert_MyNewTable(txn, 2, 19823);
        env.insert_MyNewTable(txn, 3, 123);
        env.insert_MyNewTable(txn, 4, MAX_U64);
        env.insert_MyNewTable(txn, 5, MAX_U64);
        env.insert_MyNewTable(txn, 6, MAX_U64);
        env.insert_MyNewTable(txn, 7, MAX_U64);
        env.insert_MyNewTable(txn, 8, 329);

        auto checkDup = [&](bool reverse, std::optional<uint64_t> startingPoint, std::vector<uint64_t> expected){
            std::vector<uint64_t> ids;

            env.foreachDup_MyNewTable__finished(txn, 123, [&](auto &view){
                ids.push_back(view.primaryKeyId);
                return true;
            }, reverse, startingPoint);

            verify(ids == expected);
        };

        checkDup(false, std::nullopt, {1, 3});
        checkDup(true, std::nullopt, {3, 1});

        // Starting point exactly matches a dup

        checkDup(false, 1, {1, 3});
        checkDup(false, 3, {3});
        checkDup(true, 3, {3, 1});
        checkDup(true, 1, {1});

        // Starting point above all dups

        checkDup(false, 4, {});
        checkDup(true, 4, {3, 1});

        {
            std::vector<uint64_t> ids;
            uint64_t count = 0;

            env.foreachDup_MyNewTable__finished(txn, 123, [&](auto &view){
                ids.push_back(view.primaryKeyId);
                return true;
            }, true, 3, &count);

            verify(ids == std::vector<uint64_t>({3, 1}));
            verify(count == 2);
        }

        txn.abort();
    }


    //// Uncomment the following line to check if CLOEXEC is working. You should *not* see a line like:
    ////   sh      27541 user    4u   REG 202,16   122880 131179 /home/user/rasgueadb-test/db/data.mdb

    //system("lsof -a -d 0-256 -p $$");


    std::cout << "All tests OK." << std::endl;

    return 0;
}
