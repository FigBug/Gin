/*
 ==============================================================================

 This file is part of the GIN library.
 Copyright (c) 2018 - 2026 by Roland Rabien.

 ==============================================================================
 */

//==============================================================================
#if GIN_UNIT_TESTS

class FileSystemWatcherTests : public juce::UnitTest
{
public:
    FileSystemWatcherTests() : juce::UnitTest ("File System Watcher", "gin") {}

    void runTest() override
    {
#if JUCE_MAC || JUCE_WINDOWS || JUCE_LINUX  // Only test on supported platforms
        testBasicConstruction();
        testFileCreation();
        testFileModification();
        testFileDeletion();
        testFolderChanged();
        testSubfolders();
#endif
#if JUCE_WINDOWS
        testDestroyUnderCpuLoad();
#endif
    }

private:
#if JUCE_MAC || JUCE_WINDOWS || JUCE_LINUX
    class TestListener : public FileSystemWatcher::Listener
    {
    public:
        std::atomic<int> fileChangedCount {0};
        std::atomic<int> folderChangedCount {0};
        FileSystemWatcher::FileSystemEvent lastEvent = FileSystemWatcher::FileSystemEvent::undefined;
        juce::File lastFile;
        juce::Array<juce::File> files;

        void fileChanged (const juce::File& f, FileSystemWatcher::FileSystemEvent fsEvent) override
        {
            fileChangedCount++;
            lastFile = f;
            lastEvent = fsEvent;
            files.add (f);
        }

        void folderChanged (const juce::File&) override
        {
            folderChangedCount++;
        }
    };

    void testBasicConstruction()
    {
        beginTest ("File System Watcher - Basic Construction");

        auto testDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("GinFSWTest_" + juce::String::toHexString (juce::Random::getSystemRandom().nextInt()));

        testDir.createDirectory();

        auto watcher = std::make_unique<FileSystemWatcher>();
        watcher->addFolder (testDir);

        // Just verify it constructs without crashing
        expect (true, "Watcher constructed successfully");

        testDir.deleteRecursively();

        juce::MessageManagerLock mmLock;
        watcher = nullptr;
    }

    void testFileCreation()
    {
        beginTest ("File System Watcher - File Creation");

        auto testDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("GinFSWTest_" + juce::String::toHexString (juce::Random::getSystemRandom().nextInt()));

        testDir.createDirectory();

        auto watcher = std::make_unique<FileSystemWatcher>();
        TestListener listener;
        watcher->addFolder (testDir);
        watcher->addListener (&listener);

        // Create a file
        juce::Thread::sleep (500);
        auto testFile = testDir.getChildFile ("test.txt");
        testFile.replaceWithText ("test content");

        // Wait for event to be processed
        int timeout = 0;
        while (listener.fileChangedCount == 0 && timeout < 2000)
        {
            juce::Thread::sleep (100);
            timeout++;
        }

        expect (listener.fileChangedCount > 0, "Should detect file creation");
        expect (listener.folderChangedCount > 0, "Should detect folder change");

        watcher->removeListener (&listener);
        testDir.deleteRecursively();

        juce::MessageManagerLock mmLock;
        watcher = nullptr;
    }

    void testFileModification()
    {
        beginTest ("File System Watcher - File Modification");

        auto testDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("GinFSWTest_" + juce::String::toHexString (juce::Random::getSystemRandom().nextInt()));

        testDir.createDirectory();

        auto testFile = testDir.getChildFile ("test.txt");
        testFile.replaceWithText ("initial content");

        // Wait a bit to let initial creation settle
        juce::Thread::sleep (100);

        auto watcher = std::make_unique<FileSystemWatcher>();
        TestListener listener;
        watcher->addFolder (testDir);
        watcher->addListener (&listener);

        // Modify the file
        juce::Thread::sleep (500);
        testFile.replaceWithText ("modified content");

        // Wait for event
        int timeout = 0;
        while (listener.fileChangedCount == 0 && timeout < 2000)
        {
            juce::Thread::sleep (100);
            timeout++;
        }

        expect (listener.fileChangedCount > 0, "Should detect file modification");

        watcher->removeListener (&listener);
        testDir.deleteRecursively();

        juce::MessageManagerLock mmLock;
        watcher = nullptr;
    }

    void testFileDeletion()
    {
        beginTest ("File System Watcher - File Deletion");

        auto testDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("GinFSWTest_" + juce::String::toHexString (juce::Random::getSystemRandom().nextInt()));

        testDir.createDirectory();

        auto testFile = testDir.getChildFile ("test.txt");
        testFile.replaceWithText ("content");

        // Wait for initial creation to settle
        juce::Thread::sleep (100);

        auto watcher = std::make_unique<FileSystemWatcher>();
        TestListener listener;
        watcher->addFolder (testDir);
        watcher->addListener (&listener);

        // Delete the file
        juce::Thread::sleep (500);
        testFile.deleteFile();

        // Wait for event
        int timeout = 0;
        while (listener.fileChangedCount == 0 && timeout < 2000)
        {
            juce::Thread::sleep (100);
            timeout++;
        }

        expect (listener.fileChangedCount > 0, "Should detect file deletion");

        watcher->removeListener (&listener);
        testDir.deleteRecursively();

        juce::MessageManagerLock mmLock;
        watcher = nullptr;
    }

    void testFolderChanged()
    {
        beginTest ("File System Watcher - Folder Changed Callback");

        auto testDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("GinFSWTest_" + juce::String::toHexString (juce::Random::getSystemRandom().nextInt()));

        testDir.createDirectory();

        auto watcher = std::make_unique<FileSystemWatcher>();
        TestListener listener;
        watcher->addFolder (testDir);
        watcher->addListener (&listener);

        // Create a file to trigger folder change
        juce::Thread::sleep (500);
        auto testFile = testDir.getChildFile ("trigger.txt");
        testFile.replaceWithText ("trigger");

        // Wait for folder changed event
        int timeout = 0;
        while (listener.folderChangedCount == 0 && timeout < 2000)
        {
            juce::Thread::sleep (100);
            timeout++;
        }

        expect (listener.folderChangedCount > 0, "Should call folderChanged callback");

        watcher->removeListener (&listener);
        testDir.deleteRecursively();

        juce::MessageManagerLock mmLock;
        watcher = nullptr;
    }

    void testSubfolders()
    {
        beginTest ("File System Watcher - Subfolders");

        auto testDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("GinFSWTest_" + juce::String::toHexString (juce::Random::getSystemRandom().nextInt()));

        auto existing = testDir.getChildFile ("existing");
        existing.createDirectory();

        auto watcher = std::make_unique<FileSystemWatcher>();
        TestListener listener;
        watcher->addFolder (testDir);
        watcher->addListener (&listener);

        // The watcher may resolve symlinks in the path it reports (FSEvents gives
        // /private/var for /var on macOS), and events for folders can arrive after
        // the events for files inside them, so compare paths relative to the test
        // folder and look at everything reported rather than just the last file
        auto waitForFile = [&] (const juce::File& f)
        {
            const auto suffix = juce::File::getSeparatorString() + f.getRelativePathFrom (testDir);

            for (int i = 0; i < 50; i++)
            {
                {
                    juce::MessageManagerLock mmLock;
                    for (const auto& reported : listener.files)
                        if (reported.getFullPathName().endsWith (suffix))
                            return true;
                }
                juce::Thread::sleep (100);
            }
            return false;
        };

        juce::Thread::sleep (500);

        auto inExisting = existing.getChildFile ("a.txt");
        inExisting.create();
        expect (waitForFile (inExisting), "Should detect a file in an existing subfolder");

        auto inNew = testDir.getChildFile ("new/nested/b.txt");
        inNew.create();
        expect (waitForFile (inNew), "Should detect a file in a new subfolder");

        watcher->removeListener (&listener);
        testDir.deleteRecursively();

        juce::MessageManagerLock mmLock;
        watcher = nullptr;
    }
#endif

#if JUCE_WINDOWS
    class Spinner : public juce::Thread
    {
    public:
        Spinner() : juce::Thread ("Spinner") {}

        void run() override
        {
            while (! threadShouldExit())
            {
            }
        }
    };

    void testDestroyUnderCpuLoad()
    {
        beginTest ("File System Watcher - Destroy Under CPU Load");

        auto testDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("GinFSWTest_" + juce::String::toHexString (juce::Random::getSystemRandom().nextInt()));

        testDir.createDirectory();

        // Load every core at low priority, which starves idle-priority threads but not normal-priority ones
        juce::OwnedArray<Spinner> spinners;

        for (int i = 0; i < 2 * juce::SystemStats::getNumCpus(); i++)
            spinners.add (new Spinner())->startThread (juce::Thread::Priority::low);

        double destroyMs = 0.0;

        {
            juce::MessageManagerLock mmLock;

            auto watcher = std::make_unique<FileSystemWatcher>();
            watcher->addFolder (testDir);

            const auto start = juce::Time::getMillisecondCounterHiRes();
            watcher = nullptr;
            destroyMs = juce::Time::getMillisecondCounterHiRes() - start;
        }

        for (auto* spinner : spinners)
            spinner->signalThreadShouldExit();

        for (auto* spinner : spinners)
            spinner->stopThread (-1);

        spinners.clear();

        expect (destroyMs < 500.0, "Should stop the watcher promptly under CPU load, took " + juce::String (destroyMs) + " ms");

        testDir.deleteRecursively();
    }
#endif
};

static FileSystemWatcherTests fileSystemWatcherTests;

#endif
