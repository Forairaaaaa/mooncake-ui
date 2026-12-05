#include "gl_api.h"

#include <type_traits>

namespace mcui::backend {
namespace {

template <typename Api, typename Visit>
void ForEachRequiredProc(Api& api, Visit visit) {
  visit(api.CreateShader, "glCreateShader");
  visit(api.ShaderSource, "glShaderSource");
  visit(api.CompileShader, "glCompileShader");
  visit(api.GetShaderiv, "glGetShaderiv");
  visit(api.GetShaderInfoLog, "glGetShaderInfoLog");
  visit(api.DeleteShader, "glDeleteShader");
  visit(api.CreateProgram, "glCreateProgram");
  visit(api.AttachShader, "glAttachShader");
  visit(api.LinkProgram, "glLinkProgram");
  visit(api.GetProgramiv, "glGetProgramiv");
  visit(api.GetProgramInfoLog, "glGetProgramInfoLog");
  visit(api.DeleteProgram, "glDeleteProgram");
  visit(api.UseProgram, "glUseProgram");
  visit(api.GetUniformLocation, "glGetUniformLocation");
  visit(api.Uniform1i, "glUniform1i");
  visit(api.Uniform1f, "glUniform1f");
  visit(api.Uniform2f, "glUniform2f");
  visit(api.Uniform4f, "glUniform4f");
  visit(api.GenVertexArrays, "glGenVertexArrays");
  visit(api.DeleteVertexArrays, "glDeleteVertexArrays");
  visit(api.BindVertexArray, "glBindVertexArray");
  visit(api.GenBuffers, "glGenBuffers");
  visit(api.DeleteBuffers, "glDeleteBuffers");
  visit(api.BindBuffer, "glBindBuffer");
  visit(api.BufferData, "glBufferData");
  visit(api.EnableVertexAttribArray, "glEnableVertexAttribArray");
  visit(api.VertexAttribPointer, "glVertexAttribPointer");
  visit(api.DrawArrays, "glDrawArrays");
  visit(api.DrawElements, "glDrawElements");
  visit(api.GenTextures, "glGenTextures");
  visit(api.DeleteTextures, "glDeleteTextures");
  visit(api.ActiveTexture, "glActiveTexture");
  visit(api.BindSampler, "glBindSampler");
  visit(api.BindTexture, "glBindTexture");
  visit(api.TexParameteri, "glTexParameteri");
  visit(api.TexImage2D, "glTexImage2D");
  visit(api.TexSubImage2D, "glTexSubImage2D");
  visit(api.PixelStorei, "glPixelStorei");
  visit(api.GenFramebuffers, "glGenFramebuffers");
  visit(api.DeleteFramebuffers, "glDeleteFramebuffers");
  visit(api.BindFramebuffer, "glBindFramebuffer");
  visit(api.FramebufferTexture2D, "glFramebufferTexture2D");
  visit(api.CheckFramebufferStatus, "glCheckFramebufferStatus");
  visit(api.BlitFramebuffer, "glBlitFramebuffer");
  visit(api.GetIntegerv, "glGetIntegerv");
  visit(api.GetError, "glGetError");
  visit(api.Viewport, "glViewport");
  visit(api.Scissor, "glScissor");
  visit(api.Enable, "glEnable");
  visit(api.Disable, "glDisable");
  visit(api.BlendFuncSeparate, "glBlendFuncSeparate");
  visit(api.BlendEquationSeparate, "glBlendEquationSeparate");
  visit(api.ClearColor, "glClearColor");
  visit(api.Clear, "glClear");
  visit(api.ColorMask, "glColorMask");
}

}

bool GlApi::Complete() const {
  bool complete = true;
  ForEachRequiredProc(*this, [&](auto proc, const char*) { complete &= proc != nullptr; });
  return complete;
}

bool LoadGlApi(GlProcLoader loader, void* user_data, GlApi& out_api) {
  out_api = {};
  if (loader == nullptr) {
    return false;
  }

  GlApi api;
  ForEachRequiredProc(api, [&](auto& proc, const char* name) {
    using Proc = std::remove_reference_t<decltype(proc)>;
    proc = reinterpret_cast<Proc>(loader(name, user_data));
  });
  if (!api.Complete()) {
    return false;
  }
  api.ReadPixels = reinterpret_cast<decltype(api.ReadPixels)>(loader("glReadPixels", user_data));
  api.PolygonMode = reinterpret_cast<decltype(api.PolygonMode)>(loader("glPolygonMode", user_data));
  out_api = api;
  return true;
}

}
