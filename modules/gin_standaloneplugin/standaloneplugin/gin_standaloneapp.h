/*
  ==============================================================================

   This file contains code adapted from the JUCE framework (the standalone
   plugin scaffolding: juce_StandaloneFilterWindow.h, StandalonePluginHolder,
   AudioProcessorPlayer and the standalone app wrapper), with Gin
   modifications copyright (c) 2018 - 2026 Roland Rabien.

   This file is part of the JUCE framework.
   Copyright (c) Raw Material Software Limited

   JUCE is an open source framework subject to commercial or open source
   licensing.

   By downloading, installing, or using the JUCE framework, or combining the
   JUCE framework with any other source code, object code, content or any other
   copyrightable work, you agree to the terms of the JUCE End User Licence
   Agreement, and all incorporated terms including the JUCE Privacy Policy and
   the JUCE Website Terms of Service, as applicable, which will bind you. If you
   do not agree to the terms of these agreements, we will not license the JUCE
   framework to you, and you must discontinue the installation or download
   process and cease use of the JUCE framework.

   JUCE End User Licence Agreement: https://juce.com/legal/juce-8-licence/

   Or: you may also use this code under the terms of the AGPLv3:
   https://www.gnu.org/licenses/agpl-3.0.en.html

   Unlike the rest of Gin, the BSD licence does NOT apply to this module:
   using it requires a JUCE licence (AGPLv3 or commercial).

   THE JUCE FRAMEWORK IS PROVIDED "AS IS" WITHOUT ANY WARRANTY, AND ALL
   WARRANTIES, WHETHER EXPRESSED OR IMPLIED, INCLUDING WARRANTY OF
   MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE, ARE DISCLAIMED.

  ==============================================================================
*/

#pragma once

class StandaloneFilterWindow;

//==============================================================================
class StandaloneFilterApp : public juce::JUCEApplication
{
public:
	StandaloneFilterApp();

	const juce::String getApplicationName() override            { return juce::CharPointer_UTF8 (JucePlugin_Name); }
	const juce::String getApplicationVersion() override         { return JucePlugin_VersionString; }
	bool moreThanOneInstanceAllowed() override                  { return true; }
	void anotherInstanceStarted (const juce::String&) override  {}

	virtual StandaloneFilterWindow* createWindow();
	virtual std::unique_ptr<StandalonePluginHolder> createPluginHolder();

	//==============================================================================
	void initialise (const juce::String&) override;
	void shutdown() override;

	//==============================================================================
	void systemRequestedQuit() override;

protected:
	juce::ApplicationProperties appProperties;
	std::unique_ptr<StandaloneFilterWindow> mainWindow;

private:
	std::unique_ptr<StandalonePluginHolder> pluginHolder;

	bool runSmokeTest (const juce::String& presetDir);
};

juce::JUCEApplicationBase* juce_CreateApplication();

