#include "Haki/Platform/Window.h"
#include "Haki/Logging/ConsoleLogger.h"
#include "Haki/AssetLoader/GltfAnimationClipLoader.h"
#include "Haki/AssetLoader/GltfMeshLoader.h"
#include "Haki/AssetLoader/GltfSkeletonLoader.h"
#include "Haki/AssetLoader/MaterialFileLoader.h"
#include "Haki/AssetLoader/ShaderFileLoader.h"
#include "Haki/AssetLoader/TextureFileLoader.h"
#include "Haki/AssetManager/AssetCatalog.h"
#include "Haki/AssetManager/AssetManager.h"
#include "Haki/Physics/PhysicsCore.h"
#include "Haki/Input/InputManager.h"
#include "Haki/Core/ProjectSettings.h"
#include "Haki/Serialization/SceneSerializer.h"
#include "Haki/Scene/SceneManager.h"
#include "Haki/Renderer/Renderer.h"
#include <fstream>
#include <vector>
int main(int argc,char**argv) {
 using namespace Haki;
 if(argc<2)return 2;
 ConsoleLogger log;Logger::SetLogger(&log);
 Window window(1600,900,"Material review capture");
 if(!window.GetNativeWindow())return 3;
 AssetManager::Initialize();
 auto catalog=std::make_shared<AssetCatalog>();auto cache=std::make_shared<GltfDocumentCache>();
 AssetManager::RegisterShaderLoader(std::make_unique<ShaderFileLoader>());
 AssetManager::RegisterTextureLoader(std::make_unique<TextureFileLoader>(catalog));
 AssetManager::RegisterMeshLoader(std::make_unique<GltfMeshLoader>(catalog,cache));
 AssetManager::RegisterSkeletonLoader(std::make_unique<GltfSkeletonLoader>(catalog,cache));
 AssetManager::RegisterAnimationClipLoader(std::make_unique<GltfAnimationClipLoader>(catalog,cache));
 AssetManager::RegisterMaterialLoader(std::make_unique<MaterialFileLoader>(catalog));
 PhysicsCore::Initialize();Input::InputManager::initialize(window.GetNativeWindow());
 Renderer renderer;std::string error;if(!renderer.Initialize({},&error))return 4;
 renderer.GetSettings()=ProjectSettings::Load("Assets/Game/Project.json",{}).Rendering;
 SceneManager manager;
 if(!manager.Initialize("Assets/Game/Project.json",std::make_shared<SceneSerializer>(catalog)))return 5;
 manager.Update(1.f/60);
 if(!manager.GetActiveScene())return 6;
 auto camera=manager.GetActiveScene()->GetPrimaryCameraView();
 if(camera && argc>2){
  if(std::string(argv[2])=="props"){
   camera->Position=glm::vec3(-10,0,8)+glm::normalize(glm::vec3(camera->WorldMatrix[2]))*7.f;
   camera->WorldMatrix[3]=glm::vec4(camera->Position,1);camera->FieldOfViewDegrees=30;
  }else{camera->WorldMatrix[3].z-=4.5f;camera->Position.z-=4.5f;}
 }
 for(int frame=0;frame<8;frame++){
  window.PollEvents();
  SceneRenderContext context;context.Render=&renderer;context.Width=window.GetWidth();context.Height=window.GetHeight();
  if(camera)context.CameraOverride=&*camera;
  manager.Render(context);
  glFinish();
  if(frame==7){
   const int w=window.GetWidth(),h=window.GetHeight();std::vector<unsigned char> pixels(w*h*3);
   glBindFramebuffer(GL_READ_FRAMEBUFFER,0);glReadBuffer(GL_BACK);glPixelStorei(GL_PACK_ALIGNMENT,1);
   glReadPixels(0,0,w,h,GL_RGB,GL_UNSIGNED_BYTE,pixels.data());
   std::ofstream out(argv[1],std::ios::binary);out<<"P6\n"<<w<<" "<<h<<"\n255\n";
   for(int y=h-1;y>=0;y--)out.write((char*)pixels.data()+y*w*3,w*3);
  }
  window.SwapBuffers();
 }
 manager.Shutdown();renderer.Shutdown();Input::InputManager::shutdown();PhysicsCore::Shutdown();AssetManager::Shutdown();return 0;
}
