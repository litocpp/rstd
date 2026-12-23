#include <rstd/macro.hpp>
#if RSTD_OS_UNIX && ! RSTD_OS_WINDOWS
#include <rstd/test/gtest.hpp>
#include <string>

import rstd;

using namespace rstd::prelude;
using namespace rstd::literals;

namespace
{

auto to_std_string(const rstd::vec::Vec<rstd::u8>& bytes) -> std::string {
    auto result = std::string {};
    result.reserve(bytes.len().to_primitive());
    for (auto index = rstd::usize(); index < bytes.len(); ++index) {
        result.push_back(static_cast<char>(bytes[index].to_primitive()));
    }
    return result;
}

struct ObservedOutput {
    rstd::vec::Vec<rstd::u8> standard_output;
    rstd::vec::Vec<rstd::u8> standard_error;
};

void observe_output(void*                       raw_context,
                    rstd::process::OutputStream stream,
                    rstd::slice<rstd::u8>       bytes) noexcept {
    [[unsafe]] {
        auto& output = *static_cast<ObservedOutput*>(raw_context);
        auto& target = stream == rstd::process::OutputStream::Stdout ? output.standard_output
                                                                     : output.standard_error;
        target.extend_from_slice(bytes);
    }
}

} // namespace

TEST(Process, ExitStatusSuccess) {
    auto s = rstd::process::ExitStatus::from_code(rstd::i32());
    EXPECT_TRUE(s.success());
    EXPECT_TRUE(s.code().is_some());
    EXPECT_EQ(s.code().unwrap(), rstd::i32());
}

TEST(Process, ExitStatusFailure) {
    auto s = rstd::process::ExitStatus::from_code(rstd::i32(1));
    EXPECT_FALSE(s.success());
    EXPECT_EQ(s.code().unwrap(), rstd::i32(1));
}

TEST(Process, CommandStatusTrue) {
    auto res = rstd::process::Command::make("true"_str).status();
    ASSERT_TRUE(res.is_ok());
    EXPECT_TRUE(res.unwrap().success());
}

TEST(Process, CommandStatusFalse) {
    auto res = rstd::process::Command::make("false"_str).status();
    ASSERT_TRUE(res.is_ok());
    EXPECT_FALSE(res.unwrap().success());
    EXPECT_EQ(res.unwrap().code().unwrap(), rstd::i32(1));
}

TEST(Process, StdioFilesSurviveRepeatedSpawnsAndReplacement) {
    using rstd::fs::File;
    using rstd::process::Stdio;
    auto temp   = rstd::fs::TempDir::make("rstd-stdio"_str).unwrap();
    auto root   = rstd::path::PathBuf::from(temp.path());
    auto input  = root.join("input"_str);
    auto output = root.join("output"_str);
    auto errors = root.join("errors"_str);
    rstd::fs::write(input.as_path(), "one\ntwo\nthree\nfour\n"_bytes).unwrap();

    auto command = rstd::process::Command::make("sh"_str);
    command.arg("-c"_str).arg("read line || exit 1; echo $line; echo err >&2"_str);
    {
        auto file = File::open(input.as_path()).unwrap();
        command.set_stdin(rstd::into(file.as_fd().try_clone_to_owned().unwrap()));
    }
    command.set_stdout(rstd::into(File::create(output.as_path()).unwrap()));
    command.set_stderr(rstd::into(File::create(errors.as_path()).unwrap()));
    ASSERT_TRUE(command.status().unwrap().success());
    command.env("PATH"_str, "/usr/bin:/bin"_str);
    auto captured = command.output().unwrap();
    ASSERT_TRUE(captured.status.success());
    EXPECT_TRUE(captured.stdout_buf.is_empty());
    EXPECT_TRUE(captured.stderr_buf.is_empty());
    EXPECT_EQ(rstd::fs::read_to_string(output.as_path()).unwrap(), "one\ntwo\n"_str);
    EXPECT_EQ(rstd::fs::read_to_string(errors.as_path()).unwrap(), "err\nerr\n"_str);

    command.set_stdout(Stdio::piped());
    auto mixed = command.output().unwrap();
    EXPECT_EQ(to_std_string(mixed.stdout_buf), "three\n");
    EXPECT_TRUE(mixed.stderr_buf.is_empty());
    EXPECT_EQ(rstd::fs::read_to_string(errors.as_path()).unwrap(), "err\nerr\nerr\n"_str);
    command.set_stdin(Stdio::null());
    EXPECT_FALSE(command.status().unwrap().success());
}

TEST(Process, OutputCapturesOnlyUnconfiguredStreams) {
    auto temp    = rstd::fs::TempDir::make("rstd-output"_str).unwrap();
    auto path    = rstd::path::PathBuf::from(temp.path()).join("output"_str);
    auto command = rstd::process::Command::make("sh"_str);
    command.arg("-c"_str).arg("echo out; echo err >&2"_str);
    command.set_stdout(rstd::into(rstd::fs::File::create(path.as_path()).unwrap()));
    auto result = command.output().unwrap();
    ASSERT_TRUE(result.status.success());
    EXPECT_TRUE(result.stdout_buf.is_empty());
    EXPECT_EQ(to_std_string(result.stderr_buf), "err\n");
    EXPECT_EQ(rstd::fs::read_to_string(path.as_path()).unwrap(), "out\n"_str);
}

TEST(Process, CommandWithArgs) {
    auto res = rstd::process::Command::make("echo"_str)
                   .arg("hello"_str)
                   .arg("world"_str)
                   .set_stdout(rstd::process::Stdio::piped())
                   .spawn();
    ASSERT_TRUE(res.is_ok());
    auto child = res.unwrap();
    EXPECT_GT(child.id(), rstd::u32());

    auto status = child.wait();
    ASSERT_TRUE(status.is_ok());
    EXPECT_TRUE(status.unwrap().success());
}

TEST(Process, CommandOutput) {
    auto res = rstd::process::Command::make("echo"_str).arg("hello"_str).output();
    ASSERT_TRUE(res.is_ok());
    auto out = res.unwrap();
    EXPECT_TRUE(out.status.success());

    // stdout should contain "hello\n"
    EXPECT_GE(out.stdout_buf.len(), rstd::usize(5));
    EXPECT_EQ(to_std_string(out.stdout_buf), "hello\n");
}

TEST(Process, CommandOutputStderr) {
    // sh -c 'echo err >&2'
    auto res =
        rstd::process::Command::make("sh"_str).arg("-c"_str).arg("echo err >&2"_str).output();
    ASSERT_TRUE(res.is_ok());
    auto out = res.unwrap();

    EXPECT_EQ(to_std_string(out.stderr_buf), "err\n");
}

TEST(Process, CommandOutputObserverForwardsAndCollectsBothStreams) {
    static thread_local ObservedOutput observed;
    observed = ObservedOutput {};
    [[unsafe]] {
        auto result = rstd::process::Command::make("sh"_str)
                          .arg("-c"_str)
                          .arg("printf out; printf err >&2"_str)
                          .output(rstd::process::OutputObserver {
                              .context = &observed,
                              .notify  = observe_output,
                          });
        ASSERT_TRUE(result.is_ok());
        EXPECT_TRUE(result->status.success());
        EXPECT_EQ(to_std_string(result->stdout_buf), "out");
        EXPECT_EQ(to_std_string(result->stderr_buf), "err");
        EXPECT_EQ(to_std_string(observed.standard_output), "out");
        EXPECT_EQ(to_std_string(observed.standard_error), "err");
    }
}

TEST(Process, CommandEnvironmentInheritsByDefault) {
    auto result = rstd::process::Command::make("/bin/sh"_str)
                      .arg("-c"_str)
                      .arg("test -n \"${PATH+x}\""_str)
                      .status();
    ASSERT_TRUE(result.is_ok());
    EXPECT_TRUE(result->success());
}

TEST(Process, CommandEnvironmentUsesLastOverride) {
    auto result = rstd::process::Command::make("/bin/sh"_str)
                      .arg("-c"_str)
                      .arg("test \"$RSTD_PROCESS_ENV_OVERRIDE\" = second"_str)
                      .env("RSTD_PROCESS_ENV_OVERRIDE"_str, "first"_str)
                      .env("RSTD_PROCESS_ENV_OVERRIDE"_str, "second"_str)
                      .status();
    ASSERT_TRUE(result.is_ok());
    EXPECT_TRUE(result->success());
}

TEST(Process, CommandEnvironmentGettersReflectFinalState) {
    auto command = rstd::process::Command::make("program"_str);
    command.env("RSTD_STATE"_str, "first"_str).env("RSTD_STATE"_str, "second"_str);
    ASSERT_EQ(command.get_envs().len(), rstd::usize(1));
    EXPECT_EQ(command.get_envs()[rstd::usize()].value->as_os_str().to_str().unwrap(), "second"_str);
    command.env_remove("RSTD_STATE"_str);
    ASSERT_EQ(command.get_envs().len(), rstd::usize(1));
    EXPECT_TRUE(command.get_envs()[rstd::usize()].value.is_none());
    command.env("RSTD_STATE"_str, "third"_str).env_clear();
    EXPECT_TRUE(command.get_envs().is_empty());
    command.env("RSTD_STATE"_str, "last"_str).env_remove("RSTD_STATE"_str);
    EXPECT_TRUE(command.get_envs().is_empty());
}

TEST(Process, CommandEnvironmentCanRemoveInheritedValue) {
    auto result = rstd::process::Command::make("/usr/bin/env"_str).env_remove("PATH"_str).output();
    ASSERT_TRUE(result.is_ok());
    EXPECT_TRUE(result->status.success());
    auto environment = to_std_string(result->stdout_buf);
    EXPECT_NE(environment.rfind("PATH=", 0), std::size_t {});
    EXPECT_EQ(environment.find("\nPATH="), std::string::npos);
}

TEST(Process, CommandEnvironmentCanClearAndAddValues) {
    auto result = rstd::process::Command::make("/usr/bin/env"_str)
                      .env_clear()
                      .env("RSTD_PROCESS_ENV_ONLY"_str, "value"_str)
                      .output();
    ASSERT_TRUE(result.is_ok());
    EXPECT_TRUE(result->status.success());
    EXPECT_EQ(to_std_string(result->stdout_buf), "RSTD_PROCESS_ENV_ONLY=value\n");
}

TEST(Process, CommandEnvironmentDoesNotMutateParent) {
    constexpr auto key = "RSTD_PROCESS_ENV_PARENT_GUARD"_str;
    ASSERT_TRUE(rstd::env::var(key).is_err());
    auto result = rstd::process::Command::make("true"_str).env(key, "child"_str).status();
    ASSERT_TRUE(result.is_ok());
    EXPECT_TRUE(result->success());
    EXPECT_TRUE(rstd::env::var(key).is_err());
}

TEST(Process, CommandEnvironmentRejectsNul) {
    auto bytes = rstd::vec::Vec<rstd::u8>::make();
    bytes.push(rstd::u8('x'));
    bytes.push(rstd::u8());
    bytes.push(rstd::u8('y'));
    [[unsafe]] {
        auto value  = rstd::ffi::OsString::from_encoded_bytes_unchecked(rstd::move(bytes));
        auto result = rstd::process::Command::make("/bin/true"_str)
                          .env("RSTD_PROCESS_ENV_NUL"_str, value.as_os_str())
                          .status();
        EXPECT_TRUE(result.is_err());
    }
}

TEST(Process, CommandCurrentDirectory) {
    auto directory = rstd::path::PathBuf::from("/"_str);
    auto res = rstd::process::Command::make("pwd"_str).current_dir(directory.as_path()).output();
    ASSERT_TRUE(res.is_ok());
    auto out = res.unwrap();
    EXPECT_TRUE(out.status.success());
    EXPECT_EQ(to_std_string(out.stdout_buf), "/\n");
}

TEST(Process, NativeProgramArgumentsEnvironmentAndDirectory) {
    using rstd::os::unix::ffi::OsStrExt;
    auto temporary = rstd::fs::TempDir::make("rstd-native-process"_str).unwrap();
    auto directory = rstd::path::PathBuf::from(temporary.path().as_os_str().to_os_string());
    directory.push(rstd::ref<rstd::path::Path>(OsStrExt::from_bytes("cwd-\xff"_bytes)));
    ASSERT_TRUE(rstd::fs::create_dir(directory.as_path()).is_ok());
    auto executable =
        directory.join(rstd::ref<rstd::path::Path>(OsStrExt::from_bytes("sh-\xfe"_bytes)));
    ASSERT_TRUE(rstd::fs::soft_link("/bin/sh"_str, executable.as_path()).is_ok());
    auto argument = OsStrExt::from_bytes("arg-\xff"_bytes);
    auto value    = OsStrExt::from_bytes("env-\xfe"_bytes);
    auto command  = rstd::process::Command::make(executable.as_path().as_os_str());
    command.arg("-c"_str)
        .arg("printf '%s|%s' \"$1\" \"$RSTD_NATIVE_VALUE\""_str)
        .arg("sh"_str)
        .arg(argument)
        .env("RSTD_NATIVE_VALUE"_str, value)
        .current_dir(directory.as_path());
    EXPECT_EQ(command.get_program(), executable.as_path().as_os_str());
    EXPECT_EQ(command.get_current_dir().unwrap().as_os_str(), directory.as_path().as_os_str());
    auto output = command.output();
    ASSERT_TRUE(output.is_ok());
    EXPECT_TRUE(output->status.success());
    EXPECT_EQ(output->stdout_buf.as_slice(), "arg-\xff|env-\xfe"_bytes);
}

TEST(Process, CommandCurrentDirectoryReportsSpawnFailure) {
    auto directory = rstd::path::PathBuf::from("/rstd-directory-that-does-not-exist"_str);
    auto result    = rstd::process::Command::make("pwd"_str)
                         .current_dir(directory.as_path())
                         .env("PATH"_str, "/usr/bin"_str)
                         .status();
    EXPECT_TRUE(result.is_err());
}

TEST(Process, CommandCurrentDirectoryWorksWithForkExecFallback) {
    auto directory = rstd::path::PathBuf::from("/"_str);
    auto result    = rstd::process::Command::make("pwd"_str)
                         .current_dir(directory.as_path())
                         .env("PATH"_str, "/bin:/usr/bin"_str)
                         .output();
    ASSERT_TRUE(result.is_ok());
    auto output = result.unwrap();
    EXPECT_TRUE(output.status.success());
    EXPECT_EQ(to_std_string(output.stdout_buf), "/\n");
}

TEST(Process, ChildTryWait) {
    auto child =
        rstd::process::Command::make("sh"_str).arg("-c"_str).arg("sleep 0.02; exit 7"_str).spawn();
    ASSERT_TRUE(child.is_ok());
    auto running = rstd::move(child).unwrap();
    auto first   = running.try_wait();
    ASSERT_TRUE(first.is_ok());

    auto status = rstd::Option<rstd::process::ExitStatus> {};
    for (int attempt = 0; attempt < 100 && status.is_none(); ++attempt) {
        rstd::thread::sleep(rstd::time::Duration::from_millis(rstd::u64(1)));
        auto waited = running.try_wait();
        ASSERT_TRUE(waited.is_ok());
        status = rstd::move(waited).unwrap();
    }
    ASSERT_TRUE(status.is_some());
    ASSERT_TRUE(status->code().is_some());
    EXPECT_EQ(*status->code(), rstd::i32(7));
    auto waited = running.wait();
    ASSERT_TRUE(waited.is_ok());
    EXPECT_EQ(*waited->code(), rstd::i32(7));
    EXPECT_EQ(running.wait().unwrap().code().unwrap(), i32(7));
    EXPECT_EQ(running.try_wait().unwrap().unwrap().code().unwrap(), i32(7));
}

TEST(Process, CommandNotFound) {
    auto res = rstd::process::Command::make("nonexistent_program_xyz_12345"_str).status();
    EXPECT_TRUE(res.is_err());
}

TEST(Process, ChildWaitRetainsExitStatus) {
    using Command = rstd::process::Command;
    auto child    = Command::make("sh"_str).arg("-c"_str).arg("exit 7"_str).spawn().unwrap();
    EXPECT_EQ(child.wait().unwrap().code().unwrap(), i32(7));
    auto repeated = child.wait();
    ASSERT_TRUE(repeated.is_ok());
    EXPECT_EQ(repeated->code().unwrap(), i32(7));
    auto polled = child.try_wait();
    ASSERT_TRUE(polled.is_ok());
    ASSERT_TRUE(polled->is_some());
    EXPECT_EQ((*polled)->code().unwrap(), i32(7));
    EXPECT_TRUE(child.kill().is_ok());
    EXPECT_EQ(child.wait().unwrap().code().unwrap(), i32(7));
}

TEST(Process, ChildInvalidWaitDoesNotReapAnotherChild) {
    using Command = rstd::process::Command;
    auto child    = Command::make("sh"_str).arg("-c"_str).arg("exit 9"_str).spawn().unwrap();
    rstd::process::Child empty;
    EXPECT_TRUE(empty.wait().is_err());
    auto waited = child.wait();
    ASSERT_TRUE(waited.is_ok());
    EXPECT_EQ(waited->code().unwrap(), i32(9));
}

TEST(Process, NativeCommandRejectsNulAtSpawn) {
    auto invalid = rstd::ref<rstd::ffi::OsStr>("bad\0value"_str);
    auto program = rstd::process::Command::make(invalid);
    EXPECT_EQ(program.get_program().as_encoded_bytes(), invalid.as_encoded_bytes());
    EXPECT_TRUE(program.spawn().is_err());
    auto argument = rstd::process::Command::make("true"_str);
    argument.arg(invalid);
    EXPECT_EQ(argument.get_args().len(), rstd::usize(1));
    EXPECT_TRUE(argument.spawn().is_err());
    auto cwd = rstd::process::Command::make("true"_str);
    cwd.current_dir(rstd::ref<rstd::path::Path>(invalid));
    EXPECT_TRUE(cwd.get_current_dir().is_some());
    EXPECT_TRUE(cwd.spawn().is_err());
}

TEST(Process, ChildStdinWrite) {
    // cat reads from stdin and writes to stdout
    auto res = rstd::process::Command::make("cat"_str)
                   .set_stdin(rstd::process::Stdio::piped())
                   .set_stdout(rstd::process::Stdio::piped())
                   .spawn();
    ASSERT_TRUE(res.is_ok());
    auto child = res.unwrap();

    // Write to child's stdin via io::Write
    auto stdin_opt = child.take_stdin();
    ASSERT_TRUE(stdin_opt.is_some());
    {
        auto stdin_h = stdin_opt.unwrap();
        auto wres    = rstd::as<rstd::io::Write>(stdin_h).write("hello pipe"_bytes);
        ASSERT_TRUE(wres.is_ok());
    } // stdin_h dropped here, child sees EOF

    // Read from child's stdout via io::Read
    auto stdout_opt = child.take_stdout();
    ASSERT_TRUE(stdout_opt.is_some());
    {
        auto stdout_h = stdout_opt.unwrap();
        auto buf      = rstd::array<rstd::u8, 64> {};
        auto rres     = rstd::as<rstd::io::Read>(stdout_h).read(buf.as_mut_slice());
        ASSERT_TRUE(rres.is_ok());
        EXPECT_EQ(rres.unwrap(), rstd::usize(10));
        auto bytes = rstd::vec::Vec<rstd::u8>::make();
        for (auto index = rstd::usize(); index < rstd::usize(10); ++index) {
            bytes.emplace_back(buf[index]);
        }
        EXPECT_EQ(to_std_string(bytes), "hello pipe");
    }

    auto status = child.wait();
    ASSERT_TRUE(status.is_ok());
    EXPECT_TRUE(status.unwrap().success());
}

TEST(Process, WaitWithOutput) {
    auto res = rstd::process::Command::make("echo"_str)
                   .arg("collected"_str)
                   .set_stdout(rstd::process::Stdio::piped())
                   .spawn();
    ASSERT_TRUE(res.is_ok());
    auto out_res = res.unwrap().wait_with_output();
    ASSERT_TRUE(out_res.is_ok());
    auto out = out_res.unwrap();
    EXPECT_TRUE(out.status.success());
    EXPECT_EQ(to_std_string(out.stdout_buf), "collected\n");
}

TEST(Process, WaitWithLargeOutputOnBothPipes) {
    auto res = rstd::process::Command::make("sh"_str)
                   .arg("-c"_str)
                   .arg("head -c 131072 /dev/zero; head -c 131072 /dev/zero >&2"_str)
                   .output();
    ASSERT_TRUE(res.is_ok());
    auto out = res.unwrap();
    EXPECT_TRUE(out.status.success());
    EXPECT_EQ(out.stdout_buf.len(), rstd::usize(131072));
    EXPECT_EQ(out.stderr_buf.len(), rstd::usize(131072));
}

TEST(Process, StdioNull) {
    auto res = rstd::process::Command::make("echo"_str)
                   .arg("silenced"_str)
                   .set_stdout(rstd::process::Stdio::null())
                   .status();
    ASSERT_TRUE(res.is_ok());
    EXPECT_TRUE(res.unwrap().success());
}
#endif
